#include "controls.h"
#include "countdown.h"
#include "delivery.h"
#include "desktop.h"
#include "library.h"
#include "message.h"
#include "notice.h"
#include "transport.h"
#include "tray.h"
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGraphicsOpacityEffect>
#include <QLockFile>
#include <QMouseEvent>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>
#include <csignal>

namespace shutter {
namespace {
constexpr int openWithin = 60000, settleWithin = 250, watchEvery = 1000;

const QList<std::pair<Transport::Form, Shape>>& forms() {
    static const QList<std::pair<Transport::Form, Shape>> all{
        {Transport::Wide, {look::wideBar, true, look::barGap}},
        {Transport::Short, {look::shortBar, true, look::barGap}},
        {Transport::Tower, {look::tower, false, look::barGap}},
        {Transport::SlimBar, {look::slimBar, true, look::slimGap}},
        {Transport::SlimTower, {look::slimTower, false, look::slimGap}}};
    return all;
}
QString lastLine(const QString& path) {
    QFile file(path);
    if (!file.open(QFile::ReadOnly))
        return {};
    for (const auto lines = file.readAll().trimmed().split('\n'); !lines.isEmpty();)
        return QString::fromUtf8(lines.last()).trimmed();
    return {};
}
} // namespace

class Controls::Frame : public Surface {
    int margin;
    bool extended = false;

  public:
    QWidget* handle = nullptr;
    explicit Frame(const QString& name, int shadow = 0)
        : Surface(name, Pointer), margin(shadow && translucent() ? shadow : 0) {}
    void set(const Room& room, const QRect& box, bool extend = false) {
        extended = extend;
        const auto bounds = extend ? room.area : box.adjusted(-margin, -margin, margin, margin);
        handle->setGeometry(box.translated(-bounds.topLeft()));
        place(screenOf(room), bounds);
        accept(extend ? QRegion() : QRegion(handle->geometry()));
        update();
    }

    void grabArea(const Place& spot, bool pressed) {
        // Hyprland releases a layer's pointer when it leaves the surface on an
        // empty workspace. Keep the same input surface until button-up.
        if (pressed == extended ||
            (pressed && (qApp->platformName() != "wayland" ||
                         qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE") ||
                         !hyprland("activewindow").object().isEmpty())))
            return;
        const auto all = rooms();
        if (spot.room < all.size())
            set(all[spot.room], spot.box, pressed);
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(rect(), Qt::transparent);
        if (cleared() || !margin || !handle->isVisible())
            return;
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.setRenderHint(QPainter::Antialiasing);
        look::drawPlate(p, handle->geometry(), 0, look::dock, margin, {});
    }
};

class Controls::Indicator final : public Frame {
    QString elapsed;
    bool paused = false;

  public:
    Place spot;
    bool moved = false;
    explicit Indicator(Controls* controls) : Frame("solar-timer") {
        handle = new QWidget(this);
        handle->setCursor(Qt::OpenHandCursor);
        handle->setAccessibleName("Recording timer");
        handle->installEventFilter(controls);
    }

    void refresh(const Session& session, const std::function<QRect()>& subject) {
        using namespace look;
        const auto label = timeText(session.ms());
        const bool stopped = session.status().state == Status::Paused;
        if (!isVisible() || elapsed.size() != label.size()) {
            auto sample = label;
            for (auto& digit : sample)
                if (digit.isDigit())
                    digit = '8';
            const QSize size(qCeil(textWidth(sample, tiny, firm)) + 3 * slimGap + 2 * recordingRadius,
                             tiny + 2 * slimGap);
            const auto all = rooms();
            if (all.isEmpty())
                return;
            const auto area = subject();
            spot = placeControls(all, area, {{size, true, slimGap}, {size, false, slimGap}});
            const auto kept = recalled("timer");
            const auto avoid = moved || spot.spot == Place::Inside ? QRect() : area;
            if (!kept.isEmpty())
                if (auto saved = keepControls(all, avoid, size, kept["screen"].toString(),
                                              {kept["x"].toDouble(), kept["y"].toDouble()}))
                    spot = *saved;
            set(all[spot.room], spot.box);
        }
        if (label != elapsed || paused != stopped) {
            elapsed = label;
            paused = stopped;
            handle->setAccessibleDescription((paused ? "Paused at " : "Recording ") + elapsed +
                                             ". Drag to move. Double-click for controls.");
            update();
        }
        show();
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(rect(), Qt::transparent);
        if (cleared())
            return;
        p.translate(handle->pos());
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        paintTime(p);
    }

  public:
    void paintTime(QPainter& p) const {
        using namespace look;
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(handle->rect(), dock);
        const double y = handle->height() / 2., center = slimGap + recordingRadius;
        drawDot(p, {center, y}, recordingRadius, paused ? recordingPaused : recording);
        drawText(p, {2 * center, y}, elapsed, tiny, ink, firm);
    }
};

class Controls::Mark final : public Surface {
    bool whole;
    bool paused = false;

  public:
    explicit Mark(bool whole) : Surface("solar-frame", Nothing), whole(whole) {}
    void setPaused(bool state) {
        if (std::exchange(paused, state) != state)
            update();
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        if (whole)
            p.fillRect(rect(), paused ? look::recordingPaused : look::recording);
        else {
            p.fillRect(rect(), look::bg);
            p.fillRect(rect().adjusted(1, 1, -1, -1), look::blue);
        }
    }
};

QString Controls::address() {
    return runtime("solar-controls.sock");
}
QString Controls::setting(const QString& name, const QString& otherwise) const {
    const auto value = recordSettings()[name];
    return value.isUndefined() ? otherwise : value.toVariant().toString();
}

Controls::Controls(bool fresh, bool summoned, QStringList options)
    : extra(std::move(options)), fresh(fresh), wanted(summoned) {
    connect(&session, &Session::changed, this, &Controls::step);
    connect(&session, &Session::finished, this, &Controls::ended);
    connect(&session, &Session::vanished, this, &Controls::broken);
    connect(&session, &Session::missing, this, [this] {
        if (this->fresh)
            refused({});
        else
            leave();
    });
    visit.setSingleShot(true);
    connect(&visit, &QTimer::timeout, this, [this] {
        if (frame && (frame->underMouse() || session.status().state == Status::Paused))
            visit.start(look::visit);
        else
            withdraw();
    });
    connect(&watch, &QTimer::timeout, this, &Controls::settle);
    const auto relocate = [this] {
        ghost.reset();
        indicator.reset();
        qDeleteAll(std::exchange(marks, {}));
        QTimer::singleShot(settleWithin, this, [this] {
            if (frame && frame->isVisible())
                appear();
            indicate();
        });
    };
    connect(qApp, &QGuiApplication::screenAdded, this, relocate);
    connect(qApp, &QGuiApplication::screenRemoved, this, relocate);

    door.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&door, &QLocalServer::newConnection, this, [this] {
        while (auto* guest = door.nextPendingConnection()) {
            connect(guest, &QLocalSocket::disconnected, guest, &QObject::deleteLater);
            connect(guest, &QLocalSocket::readyRead, this, [this, guest] {
                const auto word = guest->readAll().trimmed();
                if (word == "show")
                    summon();
                else if (word == "skip" && !went) {
                    pendingSkip = true;
                    if (count)
                        go();
                } else if (word == "hide")
                    conceal();
            });
        }
    });
    QLocalServer::removeServer(address());
    if (!door.listen(address()))
        qWarning().noquote() << "Recording controls:" << door.errorString();
    if (fresh)
        launch();
    else
        session.open(5000);
}
Controls::~Controls() {
    qDeleteAll(marks);
    delete count;
}

void Controls::launch() {
    const auto log = runtime("solar-record.log");
    QFile::remove(log);
    QProcess job;
    job.setProgram(Delivery::cli());
    if (const auto front = frontApp(); !front.isEmpty() && !extra.contains("--app"))
        extra << "--app" << front;
    job.setArguments(QStringList{"record", "--arm"} + extra);
    job.setStandardInputFile(QProcess::nullDevice());
    job.setStandardOutputFile(log);
    job.setStandardErrorFile(log, QIODevice::Append);
    if (!job.startDetached(&engine))
        return refused("Solar could not start its recorder.");
    session.open(openWithin);
    auto* alive = new QTimer(this);
    connect(alive, &QTimer::timeout, this, [this, alive, log] {
        if (session.connected() || leaving)
            alive->deleteLater();
        else if (kill(pid_t(engine), 0) != 0) {
            alive->deleteLater();
            session.close();
            refused(lastLine(log));
        }
    });
    alive->start(100);
}
void Controls::refused(const QString& reason) {
    if (std::exchange(leaving, true))
        return;
    if (count)
        count->hide();
    if (frame)
        frame->hide();
    indicator.reset();
    Message::say("error", went ? "Recording stopped" : "Recording did not start",
                 reason.isEmpty() ? QString("The recorder gave no reason.") : reason,
                 {{"Try again",
                   {},
                   look::Tap::Main,
                   [again = QStringList{"record", "start"} + extra] {
                       Delivery::detach(Delivery::cli(), again);
                   }},
                  {"Change settings",
                   {},
                   look::Tap::Soft,
                   [] { Delivery::detach(Delivery::cli(), {"record", "setup"}); }}},
                 [this] { leave(); });
}

QRect Controls::subject() const {
    const auto& s = session.status();
    if (s.source == "camera" || s.source == "audio" || s.source == "mic")
        return {};
    if (!s.region.isEmpty())
        return fromRecorder(s.region);
    const auto all = rooms();
    QRect whole;
    for (const auto& room : all) {
        if (room.name == s.display)
            return room.area;
        whole |= room.area;
    }
    return whole;
}
bool Controls::seen() const {
    const auto& source = session.status().source;
    return source != "camera" && source != "audio" && source != "mic" && source != "window";
}

void Controls::step() {
    const auto& s = session.status();
    if (!tray)
        listen();
    if (s.state == Status::Ready && !went)
        countDown();
    else if (s.live())
        live();
    else if (s.state == Status::Saving && !leaving && presence == Visiting)
        withdraw();
    if (frame && !frame->cleared())
        bar->update();
    indicate();
}
void Controls::listen() {
    tray = new Tray(this, session);
    connect(tray, &Tray::open, this, &Controls::summon);
    connect(tray, &Tray::stop, this, &Controls::stop);
    connect(tray, &Tray::discard, this, [this] {
        summon();
        if (bar)
            bar->askDiscard();
    });
    connect(tray, &Tray::lastRecording, this,
            [] { Delivery::detach(QCoreApplication::applicationFilePath(), {"--last"}); });
    connect(tray, &Tray::folder, this, [this] {
        const auto file = session.status().file;
        QDesktopServices::openUrl(
            QUrl::fromLocalFile(file.isEmpty() ? recordFolder() : QFileInfo(file).absolutePath()));
    });
}

void Controls::countDown() {
    if (count)
        return;
    const auto& s = session.status();
    const int seconds = setting("countdown", "0").toInt();
    if (pendingSkip || seconds <= 0 || s.replay || !Surface::placeable())
        return go();
    const auto area = subject();
    const auto all = rooms();
    const auto name = s.source == "region"   ? "Region"
                      : s.source == "window" ? "Window"
                      : s.source == "camera" ? "Camera"
                      : area.isEmpty()       ? "Audio only"
                                             : "Screen";
    auto about = QString(name);
    if (!s.size.isEmpty() && !area.isEmpty())
        about += QString("  ·  %1 × %2").arg(s.size.width()).arg(s.size.height());
    count = new Countdown(screenOf(all[roomFor(all, area)]), area, about);
    connect(count, &Countdown::done, this, &Controls::go);
    connect(count, &Countdown::cancelled, this, &Controls::cancel);
    count->start(seconds);
}
void Controls::go() {
    if (std::exchange(went, true))
        return;
    const auto begin = [this] {
        session.send("go", [this](bool ok, const QByteArray&) {
            if (!ok && !session.status().live())
                session.send("discard");
        });
    };
    if (!count)
        return begin();
    count->vanish([this, begin] {
        delete count;
        begin();
    });
}
void Controls::cancel() {
    if (std::exchange(went, true))
        return;
    leaving = true;
    session.send("discard");
    count->vanish([this] {
        delete count;
        leave();
    });
}

Controls::Presence Controls::decide() const {
    const auto& s = session.status();
    const auto choice = setting("controls", "auto");
    if (choice == "auto" && s.filming() && Surface::placeable())
        return Visiting;
    const bool reachable = Tray::possible() || keys().any();
    if (!reachable || choice == "always")
        return Standing;
    if (choice == "never")
        return Absent;
    if (!s.filming())
        return Absent;
    return seen() && find(false).spot == Place::Inside ? Visiting : Standing;
}
Place Controls::find(bool chosen) const {
    const auto all = rooms();
    const auto area = subject();
    QList<Shape> shapes;
    for (const auto& [form, shape] : forms())
        shapes << shape;
    const auto best = placeControls(all, area, shapes);
    if (!chosen)
        return best;
    const auto kept = recalled("controls");
    const int form = std::clamp(kept["form"].toInt(best.shape), 0, int(shapes.size()) - 1);
    const bool open = best.spot == Place::Inside || !seen();
    if (auto place =
            keepControls(all, open ? QRect() : area, shapes[form].size, kept["screen"].toString(),
                         {kept["x"].toDouble(), kept["y"].toDouble()})) {
        place->shape = form;
        if (best.spot == Place::Inside)
            place->spot = Place::Inside;
        return *place;
    }
    return best;
}
void Controls::live() {
    if (presence != Unknown)
        return;
    presence = decide();
    watch.start(watchEvery);
    if (presence == Standing)
        appear();
    else if (std::exchange(wanted, false))
        summon();
}
void Controls::settle() {
    const auto& s = session.status();
    if (!s.live())
        return;
    const auto now = decide();
    if (now != presence && !ghost) {
        presence = now;
        if (presence == Standing)
            appear();
        else
            withdraw();
    }
    indicate();
}
void Controls::appear() {
    if (!session.status().live() || presence == Unknown)
        return;
    if (!frame) {
        frame = std::make_unique<Frame>("solar-controls", look::castControls);
        bar = new Transport(frame.get(), session);
        frame->handle = bar;
        new look::Ring(frame.get());
        connect(bar, &Transport::stop, this, &Controls::stop);
        connect(bar, &Transport::resume, this, &Controls::resume);
        connect(bar, &Transport::discard, this, [this] { session.send("discard"); });
        connect(bar, &Transport::screenshot, this, &Controls::screenshot);
        bar->setCursor(Qt::OpenHandCursor);
        bar->installEventFilter(this);
    }
    spot = find(true);
    const auto form = forms()[spot.shape].first;
    if (bar->form() != form)
        bar->shape(form);
    frame->set(rooms()[spot.room], spot.box);
    if (presence == Standing || frame->isVisible() || visit.isActive()) {
        if (indicator)
            indicator->hide();
        frame->show();
    }
}
void Controls::summon() {
    concealed = false;
    if (!session.status().live()) {
        wanted = true;
        return;
    }
    if (presence == Standing) {
        recall("controls", {});
        return appear();
    }
    visit.start(look::visit);
    if (!frame || !frame->isVisible())
        appear();
}
void Controls::conceal() {
    concealed = true;
    if (indicator)
        indicator->vanish();
    withdraw();
}
void Controls::indicate() {
    mark();
    const auto& s = session.status();
    if (leaving || concealed || presence != Visiting || !s.live() || !s.filming() ||
        !Surface::placeable() || (frame && frame->isVisible())) {
        if (indicator && indicator->isVisible() && !indicator->cleared())
            indicator->hide();
        return;
    }
    if (!indicator)
        indicator = std::make_unique<Indicator>(this);
    indicator->refresh(session, [this] { return subject(); });
    if (ghost)
        ghost->update();
}
void Controls::withdraw(std::function<void()> then) {
    visit.stop();
    if (frame)
        frame->vanish([this, then = std::move(then)] {
            if (then)
                then();
            indicate();
        });
    else if (then)
        then();
}
void Controls::mark() {
    const auto& s = session.status();
    const bool whole = s.source == "screen";
    if (!s.live() || !s.filming() || leaving || setting("frame", "true") != "true" ||
        (!whole && s.source != "region") || (whole && presence == Absent) || !Surface::placeable()) {
        qDeleteAll(std::exchange(marks, {}));
        return;
    }
    if (marks.isEmpty()) {
        const auto all = rooms();
        const auto area = subject();
        auto add = [&](const Room& room, const QRect& strip) {
            auto* mark = new Mark(whole);
            mark->place(screenOf(room), strip);
            mark->show();
            marks << mark;
        };
        if (whole) {
            for (const auto& room : all)
                if (area.contains(room.area))
                    for (const auto& strip : screenEdges(room.area, look::screenLine))
                        add(room, strip);
        } else if (!all.isEmpty()) {
            for (const auto& strip :
                 cornerMarks(all, area, look::markLength, look::markWidth, look::markGap))
                add(all[roomFor(all, strip)], strip);
        }
    }
    for (auto* mark : marks)
        mark->setPaused(s.state == Status::Paused);
}

bool Controls::eventFilter(QObject* object, QEvent* event) {
    const auto type = event->type();
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonDblClick &&
        type != QEvent::MouseMove && type != QEvent::MouseButtonRelease)
        return false;
    auto* handle = static_cast<QWidget*>(object);
    const auto* mouse = static_cast<QMouseEvent*>(event);
    const bool timer = handle != bar;
    auto* layer = timer ? static_cast<Frame*>(indicator.get()) : frame.get();
    const auto& origin = timer ? indicator->spot : spot;
    if (type == QEvent::MouseMove) {
        if (!(mouse->buttons() & Qt::LeftButton))
            return false;
        const auto offset = (mouse->position() - held).toPoint();
        if (ghost || offset.manhattanLength() >= QApplication::startDragDistance()) {
            opening = false;
            drag(handle, offset);
        }
        return true;
    }
    if (mouse->button() == Qt::RightButton && type == QEvent::MouseButtonRelease) {
        if (timer && (keys().print || Tray::possible()))
            conceal();
        else if (!timer && presence != Standing)
            withdraw();
        return true;
    }
    if (mouse->button() != Qt::LeftButton)
        return false;
    if (type == QEvent::MouseButtonRelease) {
        if (ghost)
            drop(handle);
        else {
            layer->grabArea(origin, false);
            if (std::exchange(opening, false))
                summon();
        }
    } else {
        held = mouse->position();
        layer->grabArea(origin, true);
        opening = timer && type == QEvent::MouseButtonDblClick;
    }
    return true;
}

// Keep the input surface still during a grab so local Wayland coordinates stay stable.
void Controls::drag(QWidget* handle, QPoint offset) {
    class Ghost final : public Surface {
        QPointer<QWidget> source;
        QPointer<Indicator> timer;
        QPixmap picture;

      public:
        Ghost(QWidget* handle, Indicator* timer)
            : Surface("solar-controls-drag", Nothing), source(handle->window()), timer(timer) {
            if (!timer)
                picture = handle->grab();
            auto* effect = new QGraphicsOpacityEffect;
            effect->setOpacity(0);
            source->setGraphicsEffect(effect);
        }
        ~Ghost() override {
            if (source)
                source->setGraphicsEffect(nullptr);
        }
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            if (timer)
                timer->paintTime(p);
            else
                p.drawPixmap(0, 0, picture);
        }
    };
    const auto all = rooms();
    if (all.isEmpty())
        return;
    visit.stop();
    if (!ghost) {
        ghost = std::make_unique<Ghost>(handle, handle == bar ? nullptr : indicator.get());
        handle->setCursor(Qt::ClosedHandCursor);
    }
    target = handle == bar ? spot : indicator->spot;
    auto& box = target.box;
    box.translate(offset);
    target.room = roomFor(all, box);
    const auto& room = all[target.room];
    box.moveLeft(std::clamp(box.left(), room.area.left(),
                            std::max(room.area.left(), room.area.right() - box.width() + 1)));
    box.moveTop(std::clamp(box.top(), room.area.top(),
                           std::max(room.area.top(), room.area.bottom() - box.height() + 1)));
    ghost->place(screenOf(room), box);
    ghost->show();
}
void Controls::drop(QWidget* handle) {
    const auto all = rooms();
    handle->setCursor(Qt::OpenHandCursor);
    // Map the drop target under the pointer before removing the preview. Moving a
    // mapped layer alone can leave Wayland pointer focus on the window beneath.
    const bool remap = qApp->platformName() == "wayland";
    if (remap)
        handle->window()->hide();
    auto preview = std::move(ghost);
    if (target.room >= all.size())
        return;
    const auto& room = all[target.room];
    const auto share = shareOf(room, target.box);
    recall(handle == bar ? "controls" : "timer",
           {{"screen", room.name}, {"x", share.x()}, {"y", share.y()}, {"form", target.shape}});
    if (handle == bar) {
        if (presence != Standing)
            visit.start(look::visit);
        appear();
    } else {
        indicator->spot = target;
        indicator->moved = true;
        indicator->set(room, target.box);
        indicator->show();
    }
}

void Controls::stop() {
    session.send(session.status().nested ? "record stop" : "stop");
}
void Controls::resume() {
    if (presence == Visiting)
        withdraw([this] { session.send("resume"); });
    else
        session.send("resume");
}
void Controls::screenshot() {
    const auto area = subject();
    QStringList args{"shot"};
    const auto shoot = [this, args] {
        concealed = true;
        Delivery::detach(Delivery::cli(), args);
        QTimer::singleShot(600, this, [this] {
            concealed = false;
            if (presence == Standing)
                appear();
            else
                indicate();
        });
    };
    if (area.isEmpty() || spot.spot == Place::Inside)
        withdraw(shoot);
    else
        shoot();
}

void Controls::ended() {
    const auto& s = session.status();
    if (s.state == Status::Saved)
        recall("last", {{"file", s.file}, {"ms", s.ms}, {"bytes", s.bytes}});
    if (s.state != Status::Failed || QFileInfo(s.file).size() > 0)
        return leave();
    refused(s.notice.isEmpty() ? QString("The recorder stopped.") : s.notice);
}
void Controls::broken() {
    const auto file = session.status().file;
    if (went || !fresh)
        if (QFileInfo(file).size() > 0) {
            recall("last", {{"file", file}, {"ms", session.status().ms}});
            if (qgetenv("SOLAR_NOTIFY") != "0" && !extra.contains("--no-notify"))
                Delivery::detach(QCoreApplication::applicationFilePath(),
                                 {"--recorded", file, "--on-click",
                                  qEnvironmentVariable("SOLAR_CLICK", "open"), "--recording-warning",
                                  "The recorder stopped by itself. Everything up to then is here."});
            return leave();
        }
    refused("The recorder stopped by itself.");
}
void Controls::leave(int code) {
    leaving = true;
    session.close();
    indicator.reset();
    if (frame)
        frame->hide();
    QTimer::singleShot(0, qApp, [code] { QCoreApplication::exit(code); });
}

namespace {
int watchRecording(Session& session, Notice& notice, int patience) {
    QObject::connect(&session, &Session::finished, &QCoreApplication::quit);
    QObject::connect(&session, &Session::vanished, &QCoreApplication::quit);
    QObject::connect(&session, &Session::missing, &QCoreApplication::quit);
    QObject::connect(&notice, &Notice::dismissed, &QCoreApplication::quit);
    QTimer::singleShot(0, &session, [&] { session.open(patience); });
    const int result = QCoreApplication::exec();
    notice.withdraw();
    return result;
}
} // namespace

int recordingStarted(bool replay) {
    const auto known = keys();
    const auto stop = known.recordNow.isEmpty() ? known.stop() : known.recordNow;
    const auto shortcut = replay ? known.replay : stop;
    const auto body = shortcut.isEmpty()
                          ? QString("Click to show controls.")
                          : shortcut + (replay ? " to save a replay." : " to stop and save.");
    const auto show = [] {
        Delivery::detach(QCoreApplication::applicationFilePath(), {"--indicator", "--controls"});
        QCoreApplication::quit();
    };
    Session session(nullptr);
    Notice notice(nullptr, replay ? "Instant replay started" : "Recording started", body,
                  {{"Show controls", show}}, Notice::Brief);
    bool shown = false;
    QObject::connect(&session, &Session::changed, &notice, [&] {
        const auto& s = session.status();
        if (s.state != Status::Recording || s.filming() == replay)
            return QCoreApplication::quit();
        if (!std::exchange(shown, true))
            notice.show();
    });
    QTimer::singleShot(Notice::Brief, &notice, &QCoreApplication::quit);
    return watchRecording(session, notice, 0);
}

int recordingNotice() {
    Session session(nullptr);
    Notice notice(nullptr, "Solar is recording", "Click to stop and save.",
                  {{"Stop and save", [&] { session.send("stop"); }}}, Notice::Persistent);
    QObject::connect(&session, &Session::opened, &notice, &Notice::show);
    return watchRecording(session, notice, 2000);
}

int recordingControls(bool fresh, bool summoned, const QStringList& extra) {
    QLockFile lock(runtime("solar-controls.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(300)) {
        QLocalSocket other;
        other.connectToServer(Controls::address());
        if (other.waitForConnected(500) && (fresh || summoned)) {
            other.write("show\n");
            other.waitForBytesWritten(500);
            other.disconnectFromServer();
        }
        return 0;
    }
    QApplication::setQuitOnLastWindowClosed(false);
    Controls controls(fresh, summoned, extra);
    return QApplication::exec();
}
} // namespace shutter
