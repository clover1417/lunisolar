#include "backends.h"
#include "desktop.h"
#include "card.h"
#include "controls.h"
#include "delivery.h"
#include "devices.h"
#include "guard.h"
#include "library.h"
#include "portal.h"
#include "preferences.h"
#include "reload.h"
#include "selection.h"
#include "session.h"
#include "shortcuts.h"
#include "surface.h"
#include <QApplication>
#include <QIcon>
#include <QClipboard>
#include <QCommandLineParser>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLabel>
#include <QLockFile>
#include <QLoggingCategory>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace shutter {
namespace {
Q_LOGGING_CATEGORY(captureDebug, "solar.capture", QtWarningMsg)

void output(const QString& text) {
    QTextStream(stdout) << text << Qt::endl;
}

int setupPortal() {
    QDialog dialog;
    dialog.setWindowTitle("Solar Capture setup");
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 24, 24, 20);
    layout->setSpacing(18);
    auto* label = new QLabel("Allow Solar to take screenshots with your desktop shortcuts. "
                             "Your desktop may save a full-screen test image when you grant access. "
                             "Solar will print its path without making a second copy.",
                             &dialog);
    label->setWordWrap(true);
    label->setMinimumWidth(340);
    layout->addWidget(label);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* request = buttons->addButton("Request access", QDialogButtonBox::ActionRole);
    request->setDefault(true);
    request->setFocus();
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(&dialog, &QDialog::rejected, [] { QCoreApplication::exit(130); });
    QObject::connect(request, &QPushButton::clicked, &dialog, [&] {
        buttons->setEnabled(false);
        portalScreenshot(&dialog, false, [](const QString& path, const QString& reason) {
            if (!path.isEmpty())
                output(path);
            else if (!reason.isEmpty())
                qWarning().noquote() << reason;
            QCoreApplication::exit(!path.isEmpty() ? 0 : reason.isEmpty() ? 130 : 1);
        });
    });
    dialog.show();
    return QCoreApplication::exec();
}

template <typename Work, typename Callback>
void background(QObject* owner, Work work, Callback callback) {
    using Result = std::invoke_result_t<Work>;
    auto* watcher = new QFutureWatcher<Result>(owner);
    QObject::connect(watcher, &QFutureWatcher<Result>::finished, owner, [watcher, callback] {
        watcher->deleteLater();
        callback(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
}

class Controller final : public QObject {
    Options config;
    bool service;
    Shortcuts keys{this};
    Delivery delivery;
    QTimer hold;
    QElapsedTimer earlyRelease;
    Gesture gesture;
    Mode mode = Mode::Screen;
    Snapshot frozen;
    bool busy = false, edit = false;
    int saving = 0;
    QTimer recordHold;
    QElapsedTimer recordDown;
    // A held key repeats on X11 without a real release in between.
    static constexpr int holdRecord = 350, repeat = 90;

    void finish(int code = 0) {
        qCDebug(captureDebug) << "finished" << code;
        hold.stop();
        gesture.reset();
        busy = false;
        frozen = {};
        if (!service)
            QCoreApplication::exit(code);
    }
    void fail(const QString& reason) {
        if (!reason.isEmpty())
            delivery.report(reason);
        finish(reason.isEmpty() ? 130 : 1);
    }
    void take(Mode action, bool forceEdit = false) {
        if (busy)
            return;
        if (saving >= 3) {
            delivery.report("Too many screenshots are still being saved");
            return;
        }
        busy = true;
        edit = forceEdit || config.edit;
        mode = edit && action == Mode::Region && !delivery.hasEditor() ? Mode::Markup : action;
        if (mode == Mode::Gesture) {
            gesture.press();
            hold.start(config.delay);
        }
        if (!config.input.isEmpty())
            return read(config.input);
        // X11 and Sway window captures can include overlapping surfaces.
        if (mode == Mode::Window && qApp->platformName() != "xcb" &&
            qEnvironmentVariableIsEmpty("SWAYSOCK"))
            return capture();
        dismissSavedCard(this, [this] { capture(); });
    }
    void capture() {
        if (config.backend == "portal")
            return portal();
        const bool window = mode == Mode::Window, cursor = config.cursor;
        if (qApp->platformName() == "xcb")
            return native(screenX11(window, cursor));
        if (!qApp->platformName().startsWith("wayland"))
            return native({{}, false, "No native capture support on this platform"});
        const auto screens = displays();
        const bool kde = qEnvironmentVariableIsSet("KDE_SESSION_VERSION") ||
                         qgetenv("XDG_CURRENT_DESKTOP").toLower().contains("kde");
        background(
            this,
            [=] {
                return kde ? screenKWin(screens, window, cursor)
                           : screenWayland(screens, window, cursor);
            },
            [this](Snapshot data) { native(std::move(data)); });
    }
    void native(Snapshot data) {
        if (!data.frames.isEmpty() || config.backend == "native")
            return received(std::move(data));
        portal(data.error);
    }
    void portal(const QString& fallback = {}) {
        portalScreenshot(this, mode == Mode::Window, [this, fallback](QString path, QString error) {
            if (!path.isEmpty())
                return read(path);
            if (error == "Desktop portal declined the request" && mode != Mode::Window)
                error += ". To request access, run solar --setup";
            if (!fallback.isEmpty() && !error.isEmpty())
                error = fallback + "; portal: " + error;
            fail(error);
        });
    }
    void read(const QString& path) {
        const auto screens = displays();
        const bool window = mode == Mode::Window;
        background(
            this, [=] { return imported(screens, path, window); },
            [this](Snapshot data) { received(std::move(data)); });
    }
    void received(Snapshot data) {
        if (!data.error.isEmpty() || data.frames.isEmpty())
            return fail(data.error.isEmpty() ? "No displays to capture" : data.error);
        frozen = std::move(data);
        if (mode == Mode::Gesture)
            return advance(gesture.received());
        advance(mode == Mode::Screen || mode == Mode::Window ? Gesture::Save : Gesture::Select);
    }
    void advance(Gesture::Action action) {
        qCDebug(captureDebug) << "gesture decision" << int(action);
        if (action == Gesture::Wait)
            return;
        hold.stop();
        if (action == Gesture::Save)
            return save(std::move(frozen));
        if (mode == Mode::Gesture) {
            if (auto s = Session::probe(); s && !s->over() && s->filming()) {
                Delivery::detach(QCoreApplication::applicationFilePath(),
                                 {"--indicator", "--controls"});
                return finish();
            }
        }
        const bool adjust = mode == Mode::Gesture || mode == Mode::Markup;
        if (adjust)
            edit = false;
        auto* selection = new Selection(
            this, std::move(frozen), mode == Mode::Color,
            [this](QImage image, QString color, Selection::Result action) {
                if (action == Selection::Result::Search)
                    return finish();
                if (action == Selection::Result::Copy && !image.isNull()) {
                    if (!delivery.copyPixels(image, !service))
                        return fail("Cannot copy this selection");
                    return finish();
                }
                if (!color.isEmpty()) {
                    delivery.publish({}, color, !service, false);
                    output(color);
                    return finish();
                }
                if (image.isNull())
                    return finish(130);
                save({{Frame{{{}, image.rect()}, std::move(image)}}, false, {}});
            },
            adjust);
        selection->show();
    }
    void save(Snapshot source) {
        ++saving;
        const auto settings = config;
        const auto time = QDateTime::currentDateTime();
        const bool editFile = edit;
        background(
            this,
            [source = std::move(source), settings, time] {
                return savePng(source.crop(), settings, time);
            },
            [this, editFile](const Saved& saved) {
                --saving;
                if (!saved.error.isEmpty())
                    delivery.report(saved.error);
                else {
                    delivery.publish(saved.path, {}, !service, editFile);
                    output(saved.path);
                }
                if (!service)
                    finish(saved.error.isEmpty() ? 0 : 1);
            });
        if (service)
            finish();
    }
    void recordKey(bool down, const QString& start = "toggle") {
        if (!down) {
            if (recordHold.isActive())
                Delivery::detach(Delivery::cli(), {"record", "toggle"});
            return recordHold.stop();
        }
        if (recordHold.isActive() || recordDown.elapsed() < repeat)
            return void(recordDown.start());
        recordDown.start();
        const auto running = Session::probe();
        if (running && running->live() && running->filming())
            recordHold.start(holdRecord);
        else
            Delivery::detach(Delivery::cli(), {"record", start});
    }
    void trigger(char key) {
        if (key == 't' || key == 'n' || key == 'y')
            return recordKey(key != 'y', key == 't' ? "choose" : "toggle");
        if (key == 's')
            return void(Delivery::detach(Delivery::cli(), {"record", "save"}));
        qCDebug(captureDebug) << "key" << key << "busy" << busy << "pending" << gesture.busy();
        if (key == 'p') {
            const bool reversed = earlyRelease.isValid() && earlyRelease.elapsed() < config.delay;
            earlyRelease.invalidate();
            take(reversed ? Mode::Screen : Mode::Gesture);
        } else if (key == 'e' || key == 'w') {
            earlyRelease.invalidate();
            take(key == 'e' ? Mode::Region : Mode::Window, key == 'e');
        } else if (key == 'r' || key == 'u') {
            if (gesture.busy()) {
                hold.stop();
                advance(gesture.release());
            } else if (key == 'u' && !busy) {
                // Two compositor execs can arrive out of order on a short tap.
                earlyRelease.start();
            }
        }
    }

  public:
    Controller(Options config, bool service)
        : config(std::move(config)), service(service), delivery(this, this->config) {
        hold.setTimerType(Qt::PreciseTimer);
        hold.setSingleShot(true);
        connect(&hold, &QTimer::timeout, this, [this] { advance(gesture.elapsed()); });
        recordDown.start();
        recordHold.setSingleShot(true);
        connect(&recordHold, &QTimer::timeout, this, [] {
            Delivery::detach(QCoreApplication::applicationFilePath(), {"--indicator", "--controls"});
        });
    }
    bool idle() const {
        return !busy && !saving && !delivery.waiting() && !QApplication::clipboard()->ownsClipboard();
    }
    void report(const QString& problem) {
        delivery.report(problem);
    }
    void start(Mode mode, bool automatic, QString publish) {
        if (!publish.isEmpty()) {
            if (publish.startsWith('#'))
                delivery.deliver({}, publish, true);
            else
                delivery.deliver(publish, {}, true);
        } else if (service) {
            if (!keys.start(automatic, [this](char key) { trigger(key); })) {
                QCoreApplication::exit(1);
                return;
            }
            if (recordSettings()["replay_autostart"].toBool() &&
                qgetenv("SOLAR_OVERLAY_RECORD") == "1" &&
                qEnvironmentVariableIsEmpty("SOLAR_SERVICE_RELOAD")) {
                bool allowed = true;
                if (!recordSettings()["replay_on_battery"].toBool(true)) {
                    const QDir supplies("/sys/class/power_supply");
                    for (const auto& name : supplies.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                        QFile status(supplies.filePath(name + "/status"));
                        if (status.open(QIODevice::ReadOnly) &&
                            status.readAll().trimmed() == "Discharging")
                            allowed = false;
                    }
                }
                if (allowed)
                    Delivery::detach(Delivery::cli(), {"record", "replay", "on"});
            }
        } else
            take(mode);
    }
};
} // namespace
} // namespace shutter

static int run(int argc, char** argv) {
    using namespace shutter;
    QCoreApplication::setApplicationName("solar-capture");
    bool control = false;
    for (int i = 1; i < argc; ++i) {
        auto arg = QByteArrayView(argv[i]);
        if (arg == "--press" || arg == "--release" || arg == "--help" || arg == "-h" ||
            arg == "--help-all" || arg == "--recording-started")
            control = true;
    }
    std::unique_ptr<QCoreApplication> app;
    if (control)
        app = std::make_unique<QCoreApplication>(argc, argv);
    else {
        if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
            if (!qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
                qputenv("QT_QPA_PLATFORM", "wayland");
            else if (qEnvironmentVariableIsEmpty("DISPLAY"))
                qputenv("QT_QPA_PLATFORM", "offscreen");
        }
        Surface::choosePlatform();
        QGuiApplication::setDesktopFileName("org.lunarsolar.Solar.Capture");
        QCoreApplication::setAttribute(Qt::AA_CompressHighFrequencyEvents, false);
        app = std::make_unique<QApplication>(argc, argv);
        QApplication::setWindowIcon(QIcon(":/look/solar.svg"));
        QApplication::setQuitOnLastWindowClosed(false);
    }
    QCommandLineParser args;
    args.setApplicationDescription(
        "Save a PNG without opening a viewer. Paths and colors are printed to stdout.");
    args.addHelpOption();
    auto publish = QCommandLineOption("publish", "Serve a saved image or color", "file");
    publish.setFlags(QCommandLineOption::HiddenFromHelp);
    auto started = QCommandLineOption("recording-started");
    started.setFlags(QCommandLineOption::HiddenFromHelp);
    args.addOptions(
        {{"region", "Freeze the desktop and select a region"},
         {"window", "Capture the active window"},
         {"color", "Pick a pixel and print its hexadecimal RGB color"},
         {"serve", "Handle Print shortcuts and manual controls"},
         {"setup", "Request portal screenshot access from a focused window"},
         {"press", "Notify the running service of Print down (--edit for Ctrl, --window for Shift)"},
         {"release", "Notify the running service of Print up"},
         {"edit", "Edit a region in place, or open a full capture in the editor"},
         {"open-editor", "Save --region on release and immediately open the picture editor"},
         {"directory", "Save directory", "directory"},
         {"filename", "Generated PNG filename (strftime)", "pattern", "%Y-%m-%d_%H-%M-%S.png"},
         {"output", "New PNG file to create", "path"},
         {"on-click", "Notification action: open, edit, reveal or executable path", "action", "open"},
         {"delay", "Wait this many seconds before the screenshot (up to 60)", "seconds", "0"},
         {"hold-ms", "Print hold time in milliseconds (50 to 5000)", "ms", "220"},
         {"no-copy", "Skip the clipboard"},
         {"no-notify", "Skip notifications"},
         {"cursor", "Include the mouse pointer on supported backends"},
         {"hook", "Call solar hook after_capture FILE on success"},
         {"backend", "Capture backend: auto, native or portal", "name", "auto"},
         {"shortcuts", "Service shortcuts: auto or manual", "mode", "auto"},
         {"input", "Use a saved image instead of capturing the desktop", "path"},
         {"controls", "Open active recording controls"},
         {"indicator", "Show recording controls"},
         {"preferences", "Open preferences"},
         {"voice", "Open the voice recorder"},
         {"camera", "Open the camera"},
         {"begin", "Start recording with the last choices"},
         {"plain", "Control the recording from a notification"},
         {"record", "Open --region --edit on the recording tools"},
         {"last", "Show the last recording"},
         {"recorded", "Show a saved recording", "file"},
         {"replay", "The recording comes from instant replay"},
         {"recording-warning", "Include an interruption warning", "detail"},
         started,
         publish});
    args.process(*app);
    const auto invalid = [](const QString& message) {
        qCritical().noquote() << "solar-capture:" << message;
        return 2;
    };
    const auto has = [&args](const QString& opt) { return args.isSet(opt); };
    const bool service = has("serve");
    // Editors launched by Print belong on the current workspace, even just after login.
    if (service)
        qunsetenv("HL_INITIAL_WORKSPACE_TOKEN");
    if (has("open-editor") && (!has("region") || has("edit")))
        return invalid("Use --open-editor with --region and without --edit");
    if (!args.positionalArguments().isEmpty() && !has("begin"))
        return invalid("Unexpected positional arguments");
    if (int(service) + has("release") + has("press") + has("publish") > 1 ||
        int(has("window")) + has("region") + has("color") > 1 ||
        ((service || has("release") || has("publish")) &&
         (has("window") || has("region") || has("color"))))
        return invalid("Select one capture mode");
    if ((has("color") && (has("edit") || has("output"))) || (service && has("output")) ||
        (has("press") && (has("color") || has("region") || (has("window") && has("edit")))))
        return invalid("Incompatible capture options");
    if (has("setup") && (service || has("press") || has("release") || has("publish") || has("input") ||
                         has("output") || has("edit") || has("region") || has("window") ||
                         has("color") || args.value("backend") == "native"))
        return invalid("Use --setup by itself to request portal access");
    if (has("press") || has("release"))
        return Shortcuts::send(has("release")  ? 'r'
                               : has("edit")   ? 'e'
                               : has("window") ? 'w'
                                               : 'p')
                   ? 0
                   : 1;
    if (has("recording-started"))
        return has("no-notify") || qgetenv("SOLAR_NOTIFY") == "0" ? 0 : recordingStarted(has("replay"));
    if (control)
        return invalid("A flag cannot be used as a filename");
    Options options;
    options.directory = args.value("directory");
    if (options.directory.isEmpty()) {
        auto pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        if (pictures.isEmpty())
            pictures = QDir::homePath() + "/Pictures";
        options.directory = pictures + "/Screenshots";
    }
    options.filename = args.value("filename");
    options.output = args.value("output");
    options.click = args.value("on-click");
    options.backend = args.value("backend");
    options.copy = !has("no-copy");
    options.notify = !has("no-notify");
    options.cursor = has("cursor");
    options.edit = has("edit") || has("open-editor");
    options.hook = has("hook");
    options.delay = args.value("hold-ms").toInt();
    options.input = args.value("input");
    if (options.delay < 50 || options.delay > 5000)
        return invalid("Invalid hold time");
    if (options.click != "open" && options.click != "edit" && options.click != "reveal" &&
        !(options.click.startsWith('/') && QFileInfo(options.click).isExecutable() &&
          QFileInfo(options.click).isFile()))
        return invalid("Invalid notification target");
    if (options.backend != "auto" && options.backend != "portal" && options.backend != "native")
        return invalid("Invalid capture backend");
    bool timed = false;
    const int wait = args.value("delay").toInt(&timed);
    if (!timed || wait < 0 || wait > 60 || (wait && service))
        return invalid("Use --delay with 0 to 60 seconds for a single screenshot");
    if (args.value("shortcuts") != "auto" && args.value("shortcuts") != "manual")
        return invalid("Invalid shortcut mode");
    for (const auto& opt : {"filename", "input", "output", "publish"})
        if (has(opt) && args.value(opt).isEmpty())
            return invalid(QString("Empty --") + opt);
    const auto mode = has("record") || (has("region") && has("edit")) ? Mode::Markup
                      : has("region")                                 ? Mode::Region
                      : has("window")                                 ? Mode::Window
                      : has("color")                                  ? Mode::Color
                                                                      : Mode::Screen;
    if ((has("region") || mode == Mode::Color) && qApp->platformName() == "offscreen")
        return invalid("Selection requires a display");
    if (has("setup")) {
        if (qApp->platformName() == "offscreen" || qApp->platformName() == "minimal")
            return invalid("Portal setup requires a desktop");
        return setupPortal();
    }
    if ((has("voice") || has("camera") || has("preferences")) && qApp->platformName() == "offscreen")
        return invalid("This window requires a desktop session");
    if (has("preferences")) {
        QApplication::setQuitOnLastWindowClosed(true);
        openPreferences(nullptr, "Screenshots", keys().list());
        return app->exec();
    }
    if (has("voice") || has("camera"))
        return recordDevice(has("camera"));
    if (has("record")) {
        if (auto status = Session::probe(); status && !status->over() && status->filming())
            return recordingControls(false, true, {});
        static QLockFile open(runtime("solar-chooser.lock"));
        open.setStaleLockTime(0);
        if (!open.tryLock())
            return 0;
        qputenv("SOLAR_OPEN_RECORD", "1");
    }
    if (has("plain"))
        return recordingNotice();
    if (has("indicator") || has("begin"))
        return recordingControls(has("begin"), has("controls"), args.positionalArguments());
    if (has("recorded") || has("last")) {
        const QFileInfo info(has("last") ? lastRecording() : args.value("recorded"));
        if (!info.isFile())
            return invalid(has("last") ? "Nothing has been recorded yet" : "Missing recording");
        return savedCard(info.absoluteFilePath(), args.value("recording-warning"), has("replay"),
                         has("last"), options);
    }
    auto controller = std::make_unique<Controller>(options, service);
    QTimer::singleShot(wait * 1000, controller.get(), [&] {
        controller->start(mode, args.value("shortcuts") == "auto", args.value("publish"));
    });
    if (!service)
        return app->exec();
    Reload reload(
        Delivery::cli(), [&] { return controller->idle(); },
        [&](const QString& problem) { controller->report("Settings not applied. " + problem); });
    const int code = app->exec();
    if (code != Reload::code)
        return code;
    controller.reset();
    qputenv("SOLAR_SERVICE_RELOAD", "1");
    return reload.restart();
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i)
        if (const QByteArrayView arg(argv[i]); arg == "--indicator" || arg == "--begin")
            return shutter::guarded(argc, argv, run);
    return run(argc, argv);
}
