#include "backends.h"
#include "selection.h"
#include "recordpanel.h"
#include "tray.h"
#include <QApplication>
#include <QFuture>
#include <QImageReader>
#include <QProcessEnvironment>
#include <QScopeGuard>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>
#include <QtConcurrent>

using namespace shutter;

namespace {
QImage swatch(QSize size, QColor color) {
    QImage image(size, QImage::Format_RGB32);
    image.fill(color);
    return image;
}
Snapshot desktop() {
    return {{{{"left", {-200, 0, 200, 100}}, swatch({300, 150}, Qt::red)},
             {{"right", {0, 0, 200, 100}}, swatch({200, 100}, Qt::green)}},
            false,
            {}};
}
QWidget* activePane() {
    for (auto* w : QApplication::topLevelWidgets())
        if (w->isVisible() && w->windowTitle() == "Solar Selection")
            return w;
    return nullptr;
}
} // namespace

class CaptureTests final : public QObject {
    Q_OBJECT
  private slots:
    void recordingIcon() {
        if (!QImageReader::supportedImageFormats().contains("svg"))
            QSKIP("Qt SVG image plugin unavailable");
        for (int size : {16, 24, 48, 96, 256}) {
            const auto icon = trayPicture(size, Mark::None).toImage();
            QCOMPARE(icon.size(), QSize(size, size));
            QVERIFY(icon.pixelColor(size / 2, size / 2).alpha() > 240);
            QVERIFY(icon.pixelColor(0, 0).alpha() < 16);
            QVERIFY(trayPicture(size, Mark::Recording).toImage() != icon);
        }
    }
    void recordRegionResize() {
        QTemporaryDir runtime;
        QVERIFY(runtime.isValid());
        const auto previous = qgetenv("XDG_RUNTIME_DIR");
        qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
        QWidget parent;
        parent.resize(1536, 864);
        const Frame frame{{"test", parent.rect()}, swatch(parent.size(), Qt::white)};
        const QRect region(181, 131, 1121, 564);
        RecordPanel panel(&parent, frame, region, false);
        if (previous.isNull())
            qunsetenv("XDG_RUNTIME_DIR");
        else
            qputenv("XDG_RUNTIME_DIR", previous);
        parent.show();
        auto* side = panel.findChild<QWidget*>("recordSide");
        QVERIFY(side && side->isVisible());
        const auto preview = panel.grab().toImage();
        const auto center = region.center();
        QVERIFY(preview.pixelColor(center).lightness() > 245);
        QVERIFY(preview.pixelColor(side->x() - 12, center.y()).lightness() < 200);
        QTest::keyClick(&panel, Qt::Key_F11);
        QVERIFY(!side->isVisible());
        QTest::mousePress(&panel, Qt::LeftButton, Qt::AltModifier, region.bottomRight());
        QTest::mouseRelease(&panel, Qt::LeftButton, Qt::AltModifier, QPoint(1225, 650));
        QVERIFY(!side->isVisible());
        QTest::keyClick(&panel, Qt::Key_F11);
        QVERIFY(side->isVisible());
        QRect result;
        panel.back = [&](QRect r) { result = r; };
        QTest::keyClick(&panel, Qt::Key_Escape);
        QCOMPARE(result, QRect(181, 131, 1044, 519));
    }
    void switchCaptureMode() {
        QTemporaryDir runtime;
        QVERIFY(runtime.isValid());
        const auto env = QProcessEnvironment::systemEnvironment();
        const auto restore = qScopeGuard([&] {
            for (auto name : {"XDG_RUNTIME_DIR", "SOLAR_OVERLAY_RECORD", "SOLAR_OPEN_RECORD",
                              "SOLAR_OVERLAY_MOTION"})
                if (env.contains(name))
                    qputenv(name, env.value(name).toLocal8Bit());
                else
                    qunsetenv(name);
        });
        qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
        qputenv("SOLAR_OVERLAY_RECORD", "1");
        qputenv("SOLAR_OVERLAY_MOTION", "1");
        qunsetenv("SOLAR_OPEN_RECORD");
        const QRect area(0, 0, 1280, 720);
        Snapshot scene{{{{"test", area}, swatch(area.size(), Qt::black)}}, false, {}};
        Selection selection(this, scene, false, {}, true);
        selection.show();
        auto* pane = activePane();
        QVERIFY(pane && QTest::qWaitForWindowExposed(pane));
        pane->resize(area.size());
        const int center = pane->width() / 2;
        const auto tabsVisible = [&] {
            const auto tabs = pane->grab({center - 130, 12, 260, 32}).toImage();
            int left = 0, right = 0;
            for (int y = 0; y < tabs.height(); ++y)
                for (int x = 0; x < tabs.width(); ++x)
                    if (qGreen(tabs.pixel(x, y)) > 150)
                        ++(x < tabs.width() / 2 ? left : right);
            return left > 10 && right > 10;
        };
        QVERIFY(tabsVisible());
        QTest::mouseClick(pane, Qt::LeftButton, {}, {center + 65, 28});
        QPointer<QWidget> side = pane->findChild<QWidget*>("recordSide");
        QVERIFY(side && side->isVisible());
        QCOMPARE(side->x(), pane->width());
        QVERIFY(tabsVisible());
        QTRY_COMPARE(side->x(), pane->width() - side->width());
        QTest::mouseClick(side->parentWidget(), Qt::LeftButton, {}, {center - 65, 28});
        QVERIFY(tabsVisible());
        QVERIFY(side && side->isVisible());
        QTRY_VERIFY(!side || !side->isVisible());
        QVERIFY(tabsVisible());
    }
    void quickTap() {
        Gesture g;
        QCOMPARE(g.release(), Gesture::Wait);
        g.press();
        g.press();
        QCOMPARE(g.received(), Gesture::Wait);
        QCOMPARE(g.release(), Gesture::Save);
        QCOMPARE(g.elapsed(), Gesture::Wait);
        QVERIFY(!g.busy());
    }
    void slowReadback() {
        Gesture g;
        g.press();
        QCOMPARE(g.release(), Gesture::Wait);
        QCOMPARE(g.elapsed(), Gesture::Wait);
        QCOMPARE(g.received(), Gesture::Save);
        g.press();
        QCOMPARE(g.elapsed(), Gesture::Wait);
        QCOMPARE(g.release(), Gesture::Wait);
        QCOMPARE(g.received(), Gesture::Select);
        QVERIFY(!g.busy());
    }
    void hold() {
        Gesture g;
        g.press();
        QCOMPARE(g.received(), Gesture::Wait);
        QCOMPARE(g.elapsed(), Gesture::Select);
        QCOMPARE(g.release(), Gesture::Wait);
        g.press();
        g.reset();
        QCOMPARE(g.release(), Gesture::Wait);
    }
    void crop() {
        const auto scene = desktop();
        QCOMPARE(scene.bounds(), QRect(-200, 0, 400, 100));
        auto left = scene.crop({-180, 30, 32, 16});
        QCOMPARE(left.size(), QSize(48, 24));
        QCOMPARE(left.pixelColor(0, 0), QColor(Qt::red));
        auto both = scene.crop({-100, 20, 200, 60});
        QCOMPARE(both.size(), QSize(300, 90));
        QCOMPARE(both.pixelColor(149, 45), QColor(Qt::red));
        QCOMPARE(both.pixelColor(150, 45), QColor(Qt::green));
        QCOMPARE(scene.crop({-20, -5, 10, 15}).size(), QSize(15, 15));
        QVERIFY(scene.crop({500, 80, 20, 10}).isNull());
        QCOMPARE(scene.crop({0, 0, 200, 100}).cacheKey(), scene.frames.last().image.cacheKey());
    }
    void pixelEdges() {
        auto frame = desktop().frames.first();
        const auto first = frame.pixels({-200, 0, 21, 1});
        const auto rest = frame.pixels({-179, 0, 179, 1});
        QCOMPARE(first.right() + 1, rest.left());
        QCOMPARE(first.width() + rest.width(), 300);
        QCOMPARE(frame.pixels(frame.display.area), frame.image.rect());
        frame.image = swatch({90, 60}, Qt::blue);
        QCOMPARE(frame.pixels({-200, 0, 1, 1}).size(), QSize(1, 1));
    }
    void saveAndLoad() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        Options o;
        o.directory = temp.filePath("nested");
        o.filename = "Solar test";
        auto source = desktop().crop();
        const auto a = savePng(source, o);
        QVERIFY2(a.error.isEmpty(), qPrintable(a.error));
        QCOMPARE(a.path, temp.filePath("nested/Solar test.png"));
        const auto b = savePng(source, o);
        QCOMPARE(b.path, temp.filePath("nested/Solar test-1.png"));
        QCOMPARE(imported({}, a.path, false).crop(), source);
        o.output = a.path;
        QVERIFY(!savePng(swatch({4, 4}, Qt::black), o).error.isEmpty());
        QCOMPARE(QImage(a.path), source);
        o.output = temp.filePath("not-png.jpg");
        QVERIFY(!savePng(source, o).error.isEmpty());
        o.output.clear();
        o.filename = "../unsafe";
        QVERIFY(!savePng(source, o).error.isEmpty());
        QVERIFY(!QFileInfo::exists(temp.filePath("unsafe.png")));
        QVERIFY(!savePng({}, o).error.isEmpty());
    }
    void concurrentSaves() {
        QTemporaryDir temp;
        Options options;
        options.directory = temp.path();
        options.filename = "frame";
        auto source = desktop().crop();
        QList<QFuture<Saved>> saves;
        for (int i = 0; i < 8; ++i)
            saves.append(QtConcurrent::run([=] { return savePng(source, options); }));
        QSet<QString> paths;
        for (auto& job : saves) {
            const auto saved = job.result();
            QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
            QCOMPARE(QImage(saved.path), source);
            paths.insert(saved.path);
        }
        QCOMPARE(paths.size(), 8);
    }
    void overlay_data() {
        QTest::addColumn<int>("action");
        QTest::newRow("drag") << 0;
        QTest::newRow("reverse") << 1;
        QTest::newRow("pick") << 2;
        QTest::newRow("escape") << 3;
        QTest::newRow("move") << 4;
        QTest::newRow("keyboard-color") << 5;
        QTest::newRow("all") << 6;
        QTest::newRow("right-click") << 7;
    }
    void overlay() {
        QFETCH(int, action);
        const auto* screen = QGuiApplication::primaryScreen();
        const auto area = screen->geometry();
        auto image = swatch(area.size(), Qt::yellow);
        image.setPixelColor(40, 30, QColor("#123abc"));
        image.setPixelColor(41, 30, QColor("#fee230"));
        image.setPixelColor(55, 45, QColor("#112233"));
        Snapshot scene{{{{screen->name(), area}, image}}, false, {}};
        QImage result;
        QString color;
        int callbacks = 0;
        auto* selection =
            new Selection(this, scene, action == 2 || action == 5, [&](QImage frame, QString hex, Selection::Result) {
                result = frame;
                color = hex;
                ++callbacks;
            });
        selection->show();
        auto* pane = activePane();
        QVERIFY(pane);
        QVERIFY(QTest::qWaitForWindowExposed(pane));
        const QPoint a(40, 30), b(99, 84);
        switch (action) {
        case 0:
        case 1:
        case 4: {
            auto from = action == 1 ? b : a, to = action == 1 ? a : b;
            QTest::mousePress(pane, Qt::LeftButton, {}, from);
            QTest::mouseMove(pane, to);
            if (action == 4) {
                QTest::keyPress(pane, Qt::Key_Space);
                to += QPoint(15, 15);
                QTest::mouseMove(pane, to);
            }
            QTest::mouseRelease(pane, Qt::LeftButton, {}, to);
            QCOMPARE(result.size(), QSize(60, 55));
            QCOMPARE(result.pixelColor(0, 0), image.pixelColor(action == 4 ? QPoint(55, 45) : a));
            break;
        }
        case 2:
            QTest::mouseClick(pane, Qt::LeftButton, {}, a);
            QCOMPARE(color, "#123ABC");
            break;
        case 3:
            QTest::keyClick(pane, Qt::Key_Escape);
            break;
        case 5:
            QTest::mouseMove(pane, b);
            QTest::mouseMove(pane, a);
            QTest::keyClick(pane, Qt::Key_Right);
            QTest::keyClick(pane, Qt::Key_Return);
            QCOMPARE(color, "#FEE230");
            break;
        case 6:
            QTest::keyClick(pane, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(pane, Qt::Key_Return);
            QCOMPARE(result, image);
            break;
        case 7:
            QTest::mouseClick(pane, Qt::RightButton, {}, b);
            break;
        }
        QCOMPARE(callbacks, 1);
        if (action == 3 || action == 7) {
            QVERIFY(result.isNull());
            QVERIFY(color.isEmpty());
        }
        QVERIFY(!activePane());
    }
};

QTEST_MAIN(CaptureTests)
#include "tests.moc"
