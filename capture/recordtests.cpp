#include "place.h"
#include "session.h"
#include "tokens.h"
#include <QDir>
#include <QProcess>
#include <QRegion>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace shutter;

namespace {
const QList<Shape> shapes{{look::wideBar, true, look::barGap},
                          {look::shortBar, true, look::barGap},
                          {look::tower, false, look::barGap},
                          {look::slimBar, true, look::slimGap},
                          {look::slimTower, false, look::slimGap}};
enum { Wide, Short, Tower, SlimBar, SlimTower };
const QSize flat = look::wideBar;
Room room(const QString& name, QRect area, int bar = 0) {
    return {name, area, area.adjusted(0, bar, 0, 0)};
}
} // namespace

class RecordTests final : public QObject {
    Q_OBJECT
    QTemporaryDir home;
    std::unique_ptr<QProcess> engine;

    void launch(const QString& mode, const QStringList& args = {}) {
        engine = std::make_unique<QProcess>();
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("XDG_RUNTIME_DIR", home.path());
        env.insert("SOLAR_DIR", home.filePath("films"));
        env.insert("SOLAR_NOTIFY", "0");
        env.insert("ENGINE_MODE", mode);
        env.insert("ENGINE_AFTER", "0.4");
        env.insert("PYTHONDONTWRITEBYTECODE", "1");
        engine->setProcessEnvironment(env);
        engine->setProcessChannelMode(QProcess::ForwardedErrorChannel);
        engine->start("python3", QStringList{ENGINE} + args + QStringList{"--no-indicator"});
        QVERIFY(engine->waitForStarted());
    }
    QString address() const {
        return home.filePath("solar-record.sock");
    }

  private slots:
    void cleanup() {
        if (engine && engine->state() != QProcess::NotRunning) {
            engine->kill();
            engine->waitForFinished();
        }
        engine.reset();
        QFile::remove(address());
    }

    void controls_data() {
        QTest::addColumn<QRect>("subject");
        QTest::addColumn<int>("spot");
        QTest::addColumn<int>("shape");
        const auto row = [](const char* name, QRect subject, int spot, int shape) {
            QTest::newRow(name) << subject << spot << shape;
        };
        row("full height at the left edge", {0, 0, 420, 864}, Place::Right, Tower);
        row("full height at the right edge", {1116, 0, 420, 864}, Place::Left, Tower);
        row("middle", {500, 200, 400, 300}, Place::Below, Wide);
        row("bottom", {500, 500, 400, 364}, Place::Above, Wide);
        row("full height with a narrow gap at the right", {0, 0, 1400, 864}, Place::Right, SlimTower);
        row("full height with a narrow gap at the left", {136, 0, 1400, 864}, Place::Left, SlimTower);
        row("full width at the top", {0, 0, 1536, 500}, Place::Below, Wide);
        row("full width with a thin gap below", {0, 0, 1536, 800}, Place::Below, SlimBar);
        row("small corner", {1500, 830, 36, 34}, Place::Above, Wide);
        row("whole screen", {0, 0, 1536, 864}, Place::Inside, Wide);
        row("almost the whole screen", {10, 10, 1516, 844}, Place::Inside, Wide);
    }
    void controls() {
        QFETCH(QRect, subject);
        QFETCH(int, spot);
        QFETCH(int, shape);
        const QList<Room> rooms{room("one", {0, 0, 1536, 864})};
        const auto place = placeControls(rooms, subject, shapes);
        QCOMPARE(int(place.spot), spot);
        QCOMPARE(place.shape, shape);
        QCOMPARE(place.box.size(), shapes[shape].size);
        QVERIFY(rooms[0].area.contains(place.box));
        QCOMPARE(place.box.intersects(subject), spot == Place::Inside);
    }
    void everyRegionHasControls() {
        const QList<Room> rooms{room("one", {0, 0, 1536, 864}, 34),
                                room("two", {1536, -200, 1080, 1920})};
        for (int x = 0; x < 1536; x += 96)
            for (int y = 0; y < 864; y += 96)
                for (int w = 48; x + w <= 1536; w += 148)
                    for (int h = 48; y + h <= 864; h += 136) {
                        const QRect subject(x, y, w, h);
                        const auto place = placeControls(rooms, subject, shapes);
                        QVERIFY(place.spot != Place::Inside);
                        QVERIFY(!place.box.intersects(subject));
                        QVERIFY(rooms[place.room].area.contains(place.box));
                    }
    }
    void otherScreen() {
        const QList<Room> rooms{room("one", {0, 0, 1920, 1080}), room("two", {1920, 0, 1536, 864})};
        const auto place = placeControls(rooms, rooms[0].area, shapes);
        QCOMPARE(place.spot, Place::Elsewhere);
        QCOMPARE(place.room, 1);
        QVERIFY(rooms[1].area.contains(place.box));
        const QRect both(1700, 0, 400, 864);
        QVERIFY(!placeControls(rooms, both, shapes).box.intersects(both));
        QCOMPARE(roomFor(rooms, both), 0);
    }
    void portraitScreen() {
        const QList<Room> rooms{room("one", {0, 0, 768, 1366})};
        const auto whole = placeControls(rooms, rooms[0].area, shapes);
        QCOMPARE(whole.shape, Wide);
        QVERIFY(rooms[0].area.contains(whole.box));
        QCOMPARE(placeControls(rooms, {0, 0, 768, 700}, shapes).shape, Wide);
        QCOMPARE(placeControls(rooms, {0, 0, 300, 1366}, shapes).shape, Tower);
    }
    void panelsStayFree() {
        const QList<Room> rooms{room("one", {0, 0, 1536, 864}, 40)};
        const auto beside = placeControls(rooms, {300, 65, 900, 799}, shapes);
        QCOMPARE(beside.spot, Place::Right);
        const auto tight = placeControls(rooms, {0, 65, 1536, 799}, shapes);
        QCOMPARE(tight.spot, Place::Above);
        QCOMPARE(tight.shape, SlimBar);
        QVERIFY(tight.box.top() >= 0);
    }
    void rememberedPlace() {
        const QList<Room> rooms{room("one", {0, 0, 1536, 864}), room("two", {1536, 0, 1920, 1080})};
        const QRect chosen({1800, 700}, flat), edge(0, 0, 420, 864);
        const auto share = shareOf(rooms[1], chosen);
        const auto kept = keepControls(rooms, edge, flat, "two", share);
        QVERIFY(kept);
        QCOMPARE(kept->box, chosen);
        QCOMPARE(kept->spot, Place::Kept);
        QVERIFY(!keepControls(rooms, {1700, 600, 900, 400}, flat, "two", share));
        QVERIFY(!keepControls(rooms, edge, flat, "gone", share));
        auto smaller = rooms;
        smaller[1].area.setSize({1280, 720});
        const auto moved = keepControls(smaller, edge, flat, "two", share);
        QVERIFY(moved && smaller[1].area.contains(moved->box));
    }
    void fullScreenOutline() {
        for (const auto& screen : {QRect(0, 0, 1536, 864), QRect(-867, 32, 867, 1541),
                                   QRect(1920, -100, 1366, 768)}) {
            QRegion outline;
            const int t = look::screenLine;
            for (const auto& edge : screenEdges(screen, t)) {
                QVERIFY(!outline.intersects(edge));
                outline += edge;
            }
            QCOMPARE(outline, QRegion(screen).subtracted(screen.adjusted(t, t, -t, -t)));
        }
    }
    void corners_data() {
        QTest::addColumn<QRect>("subject");
        QTest::addColumn<int>("count");
        QTest::newRow("middle") << QRect(500, 200, 400, 300) << 8;
        QTest::newRow("full height at the left edge") << QRect(0, 0, 420, 864) << 2;
        QTest::newRow("top left") << QRect(0, 0, 400, 300) << 4;
        QTest::newRow("whole screen") << QRect(0, 0, 1536, 864) << 0;
        QTest::newRow("tiny") << QRect(700, 400, 8, 8) << 8;
    }
    void corners() {
        QFETCH(QRect, subject);
        QFETCH(int, count);
        const auto marks = cornerMarks({room("one", {0, 0, 1536, 864})}, subject, 24, 3, 2);
        QCOMPARE(marks.size(), count);
        for (const auto& mark : marks)
            QVERIFY(!mark.intersects(subject));
    }

    void session() {
        launch("normal",
               {"--arm", "--mic", "default", "--camera", "/dev/video0", "--region", "0,0 420x864"});
        Session session(nullptr, address());
        QSignalSpy finished(&session, &Session::finished), vanished(&session, &Session::vanished);
        session.open(5000);
        QTRY_COMPARE_WITH_TIMEOUT(session.status().state, Status::Ready, 5000);
        QCOMPARE(session.status().region, QRect(0, 0, 420, 864));
        QCOMPARE(session.status().size, QSize(420, 864));
        QCOMPARE(session.ms(), 0);
        QVERIFY(session.status().minutesLeft > 100 && session.status().freeBytes > 0);
        const auto send = [&](const QString& command) {
            QString answer;
            session.send(command, [&](bool ok, const QByteArray& text) {
                answer = ok ? text : text.isEmpty() ? "silence" : "refused";
            });
            [[maybe_unused]] const bool came = QTest::qWaitFor([&] { return !answer.isEmpty(); });
            return answer;
        };
        QCOMPARE(send("pause"), "refused");
        QCOMPARE(send("go"), "ok");
        QTRY_COMPARE(session.status().state, Status::Recording);
        const auto before = session.ms();
        QTest::qWait(40);
        QVERIFY(session.ms() > before);
        QTRY_VERIFY(session.status().micLevel > 0 && session.status().soundLevel > 0);
        QCOMPARE(send("toggle-pause"), "ok");
        QTRY_COMPARE(session.status().state, Status::Paused);
        const auto held = session.ms();
        QTest::qWait(150);
        QCOMPARE(session.ms(), held);
        QCOMPARE(send("resume"), "ok");
        QCOMPARE(send("toggle-mute"), "ok");
        QTRY_VERIFY(session.status().micMuted);
        QCOMPARE(send("mute sound"), "ok");
        QTRY_VERIFY(session.status().soundMuted);
        QCOMPARE(send("volume mic 1.5"), "ok");
        QCOMPARE(send("volume mic 3"), "refused");
        QCOMPARE(send("camera off"), "ok");
        QTRY_VERIFY(session.status().camera && !session.status().cameraOn);
        QCOMPARE(send("camera move 0.1 0.2 0.3"), "ok");
        QTRY_COMPARE(session.status().cameraBox.topLeft(), QPointF(.1, .2));
        QTRY_VERIFY(session.ms() > 1300);
        QCOMPARE(send("stop at 1100"), "stopping");
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(session.status().state, Status::Saved);
        QCOMPARE(session.status().ms, 1100);
        QCOMPARE(QFileInfo(session.status().file).size(), session.status().bytes);
        QCOMPARE(vanished.size(), 0);
        QVERIFY(!session.connected());
    }
    void discard() {
        launch("normal");
        Session session(nullptr, address());
        QSignalSpy finished(&session, &Session::finished);
        session.open(5000);
        QTRY_COMPARE_WITH_TIMEOUT(session.status().state, Status::Recording, 5000);
        session.send("discard");
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(session.status().state, Status::Discarded);
        QVERIFY(!QFileInfo::exists(session.status().file));
    }
    void badEndings() {
        launch("die");
        Session session(nullptr, address());
        QSignalSpy finished(&session, &Session::finished), vanished(&session, &Session::vanished),
            missing(&session, &Session::missing);
        session.open(5000);
        QTRY_COMPARE_WITH_TIMEOUT(vanished.size(), 1, 6000);
        QCOMPARE(finished.size(), 0);
        QCOMPARE(missing.size(), 0);
        QVERIFY(!session.status().file.isEmpty());
        cleanup();
        launch("fail");
        session.open(5000);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 6000);
        QCOMPARE(session.status().state, Status::Failed);
        QCOMPARE(session.status().notice, "The graphics card stopped");
        cleanup();
        session.open(200);
        QTRY_COMPARE_WITH_TIMEOUT(missing.size(), 1, 1000);
    }
    void unknownValues() {
        const auto sparse = Status::read({{"ms", 1200}, {"later", true}});
        QCOMPARE(sparse.state, Status::Recording);
        QCOMPARE(sparse.ms, 1200);
        QCOMPARE(sparse.bytes, -1);
        QCOMPARE(sparse.micLevel, -1.);
        QVERIFY(!sparse.sound && !sparse.camera && sparse.region.isEmpty() && sparse.notice.isEmpty());
    }
};

QTEST_GUILESS_MAIN(RecordTests)
#include "recordtests.moc"
