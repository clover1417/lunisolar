#include "ink.h"
#include "../capture/preferences.h"
#include <QApplication>
#include "studio.h"
#include <QGuiApplication>
#include <QIcon>
#include <QJsonDocument>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTextStream>
#include <QTimer>
#include <clocale>

namespace {
// Finish local QML incubation before Qt picks the target of the first input event.
class FirstInput final : public QObject {
    bool eventFilter(QObject* window, QEvent* event) override {
        switch (event->type()) {
        case QEvent::ShortcutOverride:
        case QEvent::KeyPress:
        case QEvent::MouseButtonPress:
        case QEvent::TouchBegin:
        case QEvent::Wheel:
        case QEvent::DragEnter:
            window->removeEventFilter(this);
            window->setProperty("deferTools", false);
            break;
        default:
            break;
        }
        return false;
    }
};
} // namespace

int main(int argc, char** argv) {
    QElapsedTimer launch;
    launch.start();
    QGuiApplication::setApplicationName("Lunar");
    QGuiApplication::setOrganizationName("Lunar");
    QGuiApplication::setDesktopFileName("org.lunarsolar.Lunar");
    QGuiApplication::setAttribute(Qt::AA_CompressHighFrequencyEvents, false);
    if (argc == 2 && QByteArrayView(argv[1]) == "--preferences") {
        QApplication app(argc, argv);
        QGuiApplication::setWindowIcon(QIcon(":/lunar.svg"));
        shutter::openPreferences(nullptr, "Viewer");
        return app.exec();
    }
    QGuiApplication app(argc, argv);
    // Qt applies the user's locale. libmpv refuses to start unless numbers use the C format.
    std::setlocale(LC_NUMERIC, "C");
    // Qt 6.4 Wayland can destroy the EGL window while QSGRenderThread is making it current.
    // Keep OpenGL, but serialize rendering with window teardown on affected runtimes.
    if (QByteArrayView(qVersion()).startsWith("6.4.") && app.platformName().startsWith("wayland") &&
        !qEnvironmentVariableIsSet("QSG_RENDER_LOOP"))
        qputenv("QSG_RENDER_LOOP", "basic");
    QGuiApplication::setWindowIcon(QIcon(":/lunar.svg"));
    QQuickStyle::setStyle("Basic");
    qmlRegisterType<TextOverlay>("Lunar.Ink", 1, 0, "TextOverlay");
    qmlRegisterType<Sample>("Lunar.Ink", 1, 0, "Sample");
    qmlRegisterType<Ink>("Lunar.Ink", 1, 0, "Ink");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND")) {
        if (app.platformName() == "offscreen" || app.platformName() == "minimal")
            QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
        else
            QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    }
    const auto initialized = launch.elapsed();
    QStringList paths;
    bool smoke = false, options = true;
    QString snapshot;
    int sampleMs = 0;
    const auto args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (options && args[i] == "--") {
            options = false;
            continue;
        }
        if (options && args[i] == "--smoke") {
            smoke = true;
            continue;
        }
        if (options && args[i] == "--probe-ms" && i + 1 < args.size()) {
            sampleMs = args[++i].toInt();
            if (sampleMs < 1 || sampleMs > 60000)
                return 5;
            smoke = true;
            continue;
        }
        if (options && args[i] == "--snapshot" && i + 1 < args.size()) {
            snapshot = args[++i];
            continue;
        }
        paths << args[i];
    }
    auto config = QJsonDocument::fromJson(qgetenv("LUNAR_SESSION")).object().toVariantMap();
    qunsetenv("LUNAR_SESSION");
    Studio studio(config, smoke);
    QString earlyError;
    const auto errors =
        QObject::connect(&studio, &Studio::error, &app, [&](const QString& e) { earlyError = e; });
    studio.open(paths);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("studio", &studio);
    engine.addImageProvider("media", new PictureProvider(&studio));
    engine.addImageProvider("preview", new PreviewProvider);
    engine.setInitialProperties({{"deferTools", !paths.isEmpty()}});
    engine.load(QUrl("qrc:/Boot.qml"));
    const auto ui = launch.elapsed();
    QObject::disconnect(errors);
    if (engine.rootObjects().isEmpty())
        return 1;
    auto window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!window)
        return 1;
    FirstInput firstInput;
    if (window->property("deferTools").toBool())
        window->installEventFilter(&firstInput);
    if (smoke) {
        QObject::connect(&studio, &Studio::error, &app, [](const QString& reason) {
            qCritical() << reason;
            QCoreApplication::exit(2);
        });
        QObject::connect(&studio, &Studio::ready, &app, [&]() {
            QObject::connect(
                window, &QQuickWindow::frameSwapped, &app,
                [&]() {
                    auto ms = launch.elapsed();
                    QTimer::singleShot(
                        sampleMs             ? sampleMs
                        : snapshot.isEmpty() ? 0
                                             : 350,
                        &app, [&, ms]() {
                            auto img = window->grabWindow();
                            if (img.isNull() || (!snapshot.isEmpty() && !img.save(snapshot))) {
                                qCritical() << "Frame unavailable";
                                app.exit(3);
                                return;
                            }
                            QTextStream(stdout)
                                << "Lunar frame " << img.width() << "x" << img.height()
                                << " ready_ms=" << ms << " platform=" << app.platformName()
                                << " app_ms=" << initialized << " qml_ms=" << (ui - initialized)
                                << " decode_ms=" << studio.info()["ms"].toLongLong() << Qt::endl;
                            if (sampleMs) {
                                QVariant report;
                                QMetaObject::invokeMethod(window, "playbackReport",
                                                          Q_RETURN_ARG(QVariant, report));
                                QTextStream(stdout) << report.toString() << Qt::endl;
                            }
                            app.quit();
                        });
                },
                static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection));
            window->update();
        });
        QTimer::singleShot(15000 + sampleMs, &app, [] {
            qCritical() << "Timed out waiting for frame";
            QCoreApplication::exit(4);
        });
    }
    if (!earlyError.isEmpty()) {
        QTimer::singleShot(0, &studio, [&] { studio.fail(earlyError); });
    } else if (smoke) {
        const auto info = studio.info();
        if (paths.isEmpty() || (info.value("loaded").toBool() && !info.value("video").toBool()))
            emit studio.ready();
    }
    return app.exec();
}
