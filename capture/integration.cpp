#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QElapsedTimer>
#include <QImage>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

namespace {
const QString portalService = "org.freedesktop.portal.Desktop";
const QString portalPath = "/org/freedesktop/portal/desktop";
const QString notifications = "org.freedesktop.Notifications";
} // namespace

class MockPortal final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.Screenshot")
    Q_PROPERTY(uint AvailableTargets READ targets CONSTANT)
  public:
    QString file;
    uint status = 0;
    QVariantMap received;
    uint targets() const {
        return 9;
    }
  public slots:
    QDBusObjectPath Screenshot(const QString&, const QVariantMap& options) {
        received = options;
        const auto sender = message().service().mid(1).replace('.', '_');
        const auto path =
            portalPath + "/request/" + sender + "/" + options.value("handle_token").toString();
        auto signal = QDBusMessage::createSignal(path, "org.freedesktop.portal.Request", "Response");
        signal << status << QVariantMap{{"uri", QUrl::fromLocalFile(file).toString()}};
        connection().send(signal);
        return QDBusObjectPath(path);
    }
};

using Pairs = QList<std::pair<QString, QVariantMap>>;
class MockShortcuts final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.GlobalShortcuts")
    QDBusObjectPath reply(const QVariantMap& options, const QVariantMap& result) {
        const auto sender = message().service().mid(1).replace('.', '_');
        const auto path =
            portalPath + "/request/" + sender + "/" + options.value("handle_token").toString();
        auto signal = QDBusMessage::createSignal(path, "org.freedesktop.portal.Request", "Response");
        signal << uint(0) << result;
        connection().send(signal);
        return QDBusObjectPath(path);
    }

  public:
    QDBusObjectPath session{portalPath + "/session/mock/test"};
    Pairs bound;
  public slots:
    QDBusObjectPath CreateSession(const QVariantMap& options) {
        return reply(options, {{"session_handle", session.path()}});
    }
    QDBusObjectPath BindShortcuts(const QDBusObjectPath& handle, const Pairs& shortcuts, const QString&,
                                  const QVariantMap& options) {
        if (handle == session)
            bound = shortcuts;
        return reply(options, {{"shortcuts", QVariant::fromValue(bound)}});
    }

  public:
    bool trigger(const QString& event, const QString& shortcut, qulonglong stamp) {
        auto msg =
            QDBusMessage::createSignal(portalPath, "org.freedesktop.portal.GlobalShortcuts", event);
        msg << QVariant::fromValue(session) << shortcut << stamp << QVariantMap{};
        return QDBusConnection::sessionBus().send(msg);
    }
};

class MockNotifications final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")
  public:
    QString app, icon, title, body, desktop;
    QStringList actions;
    int timeout = 0;
    uint id = 10;
  public slots:
    uint Notify(const QString& name, uint, const QString& image, const QString& summary,
                const QString& text, const QStringList& buttons, const QVariantMap& hints, int expiry) {
        app = name;
        icon = image;
        title = summary;
        body = text;
        actions = buttons;
        desktop = hints.value("desktop-entry").toString();
        timeout = expiry;
        return ++id;
    }
  signals:
    void ActionInvoked(uint id, QString action);
    void NotificationClosed(uint id, uint reason);
    void ActivationToken(uint id, QString token);
};

class Integration final : public QObject {
    Q_OBJECT
    MockPortal portal;
    MockNotifications notices;
    QTemporaryDir temp;
    QProcess process;
    QImage source;
    QString program;
    int run(const QStringList& args) {
        process.start(program, args);
        if (!process.waitForStarted())
            return -1;
        QElapsedTimer timer;
        timer.start();
        while (process.state() != QProcess::NotRunning && timer.elapsed() < 3500)
            QTest::qWait(5);
        if (process.state() != QProcess::NotRunning)
            return -2;
        if (process.exitStatus() != QProcess::NormalExit)
            return -3;
        return process.exitCode();
    }
    static QByteArray read(const QString& path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        return file.readAll().trimmed();
    }
  private slots:
    void initTestCase() {
        QVERIFY(temp.isValid());
        program = temp.filePath("solar-capture");
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath() + "/solar-capture", program));
        source = QImage(128, 96, QImage::Format_RGB32);
        source.fill(QColor("#23aaff"));
        portal.file = temp.filePath("input.png");
        QVERIFY(source.save(portal.file));
        QFile stub(temp.filePath("solar"));
        QVERIFY(stub.open(QIODevice::WriteOnly));
        stub.write("#!/bin/sh\nprintf '%s\\n' \"$@\" >> \"$HOME/events\"\n");
        stub.close();
        QVERIFY(stub.setPermissions(QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        QVERIFY(stub.link(temp.filePath("lunar")));
        QVERIFY(stub.link(temp.filePath("lunar-gui")));
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("HOME", temp.path());
        env.insert("XDG_RUNTIME_DIR", temp.path());
        env.insert("QT_QPA_PLATFORM", "offscreen");
        env.remove("WAYLAND_DISPLAY");
        env.remove("DISPLAY");
        env.remove("SOLAR_NOTIFY");
        env.remove("SOLAR_OPEN_PROVIDER");
        env.remove("SOLAR_EDIT_PROVIDER");
        process.setProcessEnvironment(env);
        auto bus = QDBusConnection::sessionBus();
        QVERIFY(bus.registerService(portalService));
        QVERIFY(bus.registerService(notifications));
        QVERIFY(
            bus.registerObject(portalPath, &portal,
                               QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllProperties));
        QVERIFY(
            bus.registerObject("/org/freedesktop/Notifications", &notices,
                               QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals));
    }
    void portalReplies() {
        QString output = temp.filePath("portal.png");
        QStringList args{"--backend", "portal", "--no-copy", "--no-notify", "--output", output};
        QCOMPARE(run(args), 0);
        QCOMPARE(QImage(output), source);
        QCOMPARE(portal.received["interactive"].toBool(), false);
        QVERIFY(!portal.received.contains("target"));
        output = temp.filePath("window.png");
        args.last() = output;
        args.append("--window");
        QCOMPARE(run(args), 0);
        QCOMPARE(portal.received["target"].toUInt(), 8U);
        QCOMPARE(QImage(output), source);
        portal.status = 1;
        QCOMPARE(run(args), 130);
        portal.status = 2;
        QCOMPARE(run(args), 1);
        portal.status = 0;
    }
    void clickAndHook() {
        const auto events = temp.filePath("events");
        const auto output = temp.filePath("capture with spaces.png");
        const QStringList args{"--input",    portal.file, "--no-copy", "--hook",
                               "--on-click", "edit",      "--output",  output};
        QCOMPARE(run(args), 0);
        QTRY_COMPARE_WITH_TIMEOUT(notices.title, "Screenshot saved", 2000);
        QVERIFY(notices.actions.contains("default"));
        QVERIFY(notices.actions.contains("reveal"));
        const QByteArray first = "hook\nafter_capture\n" + output.toUtf8();
        QTRY_COMPARE_WITH_TIMEOUT(read(events), first, 2000);
        emit notices.ActionInvoked(notices.id, "untrusted");
        emit notices.ActivationToken(notices.id, "token");
        emit notices.ActionInvoked(notices.id, "default");
        emit notices.NotificationClosed(notices.id, 2);
        const auto expected = first + "\nedit\n" + output.toUtf8();
        QTRY_COMPARE_WITH_TIMEOUT(read(events), expected, 2000);
        QCOMPARE(run(args + QStringList{"--no-notify"}), 1);
        QTest::qWait(100);
        QCOMPARE(read(events), expected);
    }
    void recordingNotifications() {
        const QString output = temp.filePath("A & B <take>.mp4");
        QVERIFY(QFile::copy(portal.file, output));
        const auto events = temp.filePath("events");
        auto expected = read(events);
        if (!expected.isEmpty())
            expected += '\n';
        const QStringList args{"--recorded", output};
        const auto before = notices.id;
        process.start(program, args + QStringList{"--recording-warning", "A < B & C"});
        QVERIFY(process.waitForStarted());
        QTRY_COMPARE_WITH_TIMEOUT(notices.id, before + 1, 2000);
        QCOMPARE(notices.app, "Solar");
        QCOMPARE(notices.icon, "org.lunarsolar.Solar");
        QCOMPARE(notices.desktop, "org.lunarsolar.Solar.Capture");
        QCOMPARE(notices.timeout, 5000);
        QCOMPARE(notices.title, "Recording saved");
        QCOMPARE(notices.body, "A &amp; B &lt;take&gt;.mp4\nA &lt; B &amp; C");
        QCOMPARE(notices.actions, QStringList({"default", "Open", "edit", "Edit", "reveal", "Folder",
                                               "more", "More"}));
        emit notices.ActionInvoked(notices.id, "untrusted");
        emit notices.ActionInvoked(notices.id, "default");
        emit notices.NotificationClosed(notices.id, 2);
        QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::NotRunning, 2000);
        QCOMPARE(process.exitCode(), 0);
        expected += "open\n" + output.toUtf8();
        QTRY_COMPARE_WITH_TIMEOUT(read(events), expected, 2000);

        process.start(program, args + QStringList{"--replay", "--on-click", "edit"});
        QVERIFY(process.waitForStarted());
        QTRY_COMPARE_WITH_TIMEOUT(notices.id, before + 2, 2000);
        QCOMPARE(notices.title, "Replay saved");
        QCOMPARE(notices.body, "A &amp; B &lt;take&gt;.mp4");
        QCOMPARE(notices.actions, QStringList({"default", "Edit", "reveal", "Show in folder",
                                               "more", "More"}));
        emit notices.NotificationClosed(notices.id, 2);
        QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::NotRunning, 2000);
        QCOMPARE(process.exitCode(), 0);
        QCOMPARE(run(args + QStringList{"--no-notify"}), 0);
        QCOMPARE(notices.id, before + 2);
        QCOMPARE(read(events), expected);
    }
    void globalShortcuts() {
        auto bus = QDBusConnection::sessionBus();
        MockShortcuts shortcuts;
        qDBusRegisterMetaType<std::pair<QString, QVariantMap>>();
        qRegisterMetaType<Pairs>("Pairs");
        qDBusRegisterMetaType<Pairs>();
        bus.unregisterObject(portalPath);
        QVERIFY(
            bus.registerObject(portalPath, &shortcuts,
                               QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals));
        QProcess service;
        service.setProcessChannelMode(QProcess::ForwardedChannels);
        service.setProcessEnvironment(process.processEnvironment());
        service.start(program, {"--serve", "--input", portal.file, "--no-copy", "--no-notify",
                                "--directory", temp.path(), "--filename", "keys.png"});
        QVERIFY(service.waitForStarted());
        QTRY_COMPARE_WITH_TIMEOUT(shortcuts.bound.size(), 6, 2000);
        QCOMPARE(shortcuts.bound[0].second["preferred_trigger"].toString(), "Print");
        QCOMPARE(shortcuts.bound[1].second["preferred_trigger"].toString(), "CTRL+Print");
        QCOMPARE(shortcuts.bound[2].second["preferred_trigger"].toString(), "SHIFT+Print");
        QCOMPARE(shortcuts.bound[3].first, "record");
        QCOMPARE(shortcuts.bound[3].second["preferred_trigger"].toString(), "LOGO+SHIFT+r");
        QCOMPARE(shortcuts.bound[4].first, "record-now");
        QCOMPARE(shortcuts.bound[4].second["preferred_trigger"].toString(), "LOGO+ALT+r");
        QCOMPARE(shortcuts.bound[5].first, "save-replay");
        QCOMPARE(shortcuts.bound[5].second["preferred_trigger"].toString(), "LOGO+ALT+g");
        QVERIFY(shortcuts.trigger("Activated", "capture", 10));
        QVERIFY(shortcuts.trigger("Deactivated", "capture", 20));
        const QString output = temp.filePath("keys.png");
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(output), 2000);
        QCOMPARE(QImage(output), source);
        QVERIFY(shortcuts.trigger("Activated", "window", 50));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(temp.filePath("keys-1.png")), 2000);
        service.terminate();
        QVERIFY(service.waitForFinished());
        bus.unregisterObject(portalPath);
        QVERIFY(
            bus.registerObject(portalPath, &portal,
                               QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllProperties));
    }
    void serviceControl() {
        const QStringList args{"--input",   portal.file,   "--no-copy", "--no-notify",
                               "--serve",   "--shortcuts", "manual",    "--directory",
                               temp.path(), "--filename",  "daemon.png"};
        QProcess service;
        service.setProcessChannelMode(QProcess::ForwardedChannels);
        service.setProcessEnvironment(process.processEnvironment());
        service.start(program, args);
        QVERIFY(service.waitForStarted());
        QTRY_COMPARE_WITH_TIMEOUT(run({"--release"}), 0, 2000);
        QCOMPARE(run(args), 1);
        QCOMPARE(run({"--press"}), 0);
        QCOMPARE(run({"--release"}), 0);
        const QString output = temp.filePath("daemon.png");
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(output), 2000);
        QCOMPARE(QImage(output), source);
        QCOMPARE(run({"--press", "--window"}), 0);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(temp.filePath("daemon-1.png")), 2000);
        QCOMPARE(run({"--release"}), 0);
        QCOMPARE(run({"--press"}), 0);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(temp.filePath("daemon-2.png")), 2000);
        service.terminate();
        QVERIFY(service.waitForFinished());
        QCOMPARE(run({"--press"}), 1);
    }
};
QTEST_GUILESS_MAIN(Integration)
#include "integration.moc"
