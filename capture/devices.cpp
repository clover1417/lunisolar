#include "devices.h"
#include "camera.h"
#include "controls.h"
#include "delivery.h"
#include "kit.h"
#include "library.h"
#include "session.h"
#include <QApplication>
#include <QCloseEvent>
#include <QFileInfo>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QProcess>
#include <QScreen>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QtEndian>
#include <cmath>

namespace shutter {
using namespace look;
void devices(QWidget* owner, std::function<void(QJsonObject)> done) {
    auto* query = new QProcess(qApp);
    QObject::connect(owner, &QObject::destroyed, query, [query, owner] {
        query->disconnect(owner);
        query->kill();
    });
    QObject::connect(query, &QProcess::finished, query, &QObject::deleteLater);
    QObject::connect(query, &QProcess::finished, owner, [query, done](int, QProcess::ExitStatus) {
        done(QJsonDocument::fromJson(query->readAllStandardOutput()).object());
    });
    QObject::connect(query, &QProcess::errorOccurred, query, [query](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            query->deleteLater();
    });
    QObject::connect(query, &QProcess::errorOccurred, owner, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            done({});
    });
    query->start(Delivery::cli(), {"record", "list", "--json", "--devices-only"});
    QTimer::singleShot(4000, query, &QProcess::kill);
}
namespace {
class View final : public QWidget {
  public:
    QImage picture;
    QList<float> levels;
    bool camera = false;
    explicit View(QWidget* host) : QWidget(host) {}
    void push(float value) {
        levels << value;
        if (levels.size() > 200)
            levels.removeFirst();
        update();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        if (camera) {
            p.setRenderHint(QPainter::Antialiasing);
            p.fillRect(rect(), QColor("#101115"));
            if (!picture.isNull()) {
                p.setRenderHint(QPainter::SmoothPixmapTransform);
                auto box = QRect(QPoint(), picture.size().scaled(size(), Qt::KeepAspectRatio));
                box.moveCenter(rect().center());
                p.drawImage(box, picture);
            } else
                drawIcon(p, "camera-off", QRectF(rect()).center(), 42, muted);
            return;
        }
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(blue, 3, Qt::SolidLine, Qt::RoundCap));
        const auto middle = height() / 2.;
        for (int x = width() - 5, i = levels.size() - 1; x >= 4; x -= 7, --i) {
            double h = i < 0 ? 1.5 : 1.5 + std::sqrt(levels[i]) * (middle - 6);
            p.drawLine(QPointF(x, middle - h), QPointF(x, middle + h));
        }
    }
};
class DeviceWindow final : public QWidget {
    bool camera, closing = false, waiting = false;
    Choice *source, *microphone;
    View* view;
    QLabel *message, *clock;
    Tap *record, *pause;
    Session session{this};
    QProcess preview, job;
    QByteArray pixels;
    QString device;
    const QString viewPath =
        QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/solar-view.ppm";
    void release() {
        if (preview.state() != QProcess::NotRunning) {
            preview.kill();
            preview.waitForFinished(900);
        }
        pixels.clear();
        view->levels.clear();
        view->picture = {};
        view->update();
    }
    void listen() {
        if (waiting || closing)
            return;
        release();
        message->clear();
        clock->setText("00:00");
        device = source->currentData().toString();
        record->setEnabled(!device.isEmpty());
        if (device.isEmpty()) {
            message->setText(camera ? "Connect a camera to record." : "No microphone found");
            return;
        }
        if (camera) {
            const auto format = cameraMode(device, 30, false);
            preview.start("ffmpeg", QStringList{"-nostdin", "-v", "error"} + format.input(device) +
                                        QStringList{"-vf",
                                                    "fps=24,scale=960:540:force_original_aspect_ratio="
                                                    "decrease,pad=960:540:(ow-iw)/2:(oh-ih)/2",
                                                    "-pix_fmt", "bgra", "-f", "rawvideo", "pipe:1"});
        } else {
            preview.start("parec",
                          {"--device=" + (device == "default" ? QString("@DEFAULT_SOURCE@") : device),
                           "--raw", "--format=s16le", "--channels=1", "--rate=24000",
                           "--latency-msec=35"});
        }
    }
    void showInput() {
        pixels += preview.readAllStandardOutput();
        if (camera) {
            constexpr int bytes = 960 * 540 * 4;
            if (pixels.size() < bytes)
                return;
            auto n = pixels.size() / bytes * bytes;
            view->picture = QImage(reinterpret_cast<const uchar*>(pixels.constData() + n - bytes), 960,
                                   540, QImage::Format_RGB32)
                                .copy();
            pixels.remove(0, n);
            view->update();
        } else {
            int peak = 0;
            for (int i = 0; i + 1 < pixels.size(); i += 2)
                peak = qMax(peak, qAbs(int(qFromLittleEndian<qint16>(pixels.constData() + i))));
            pixels.remove(0, pixels.size() / 2 * 2);
            view->push(peak / 32768.f);
        }
    }
    void populate(const QJsonObject& data) {
        const auto previous = recalled("devices");
        auto names = data["microphones"].toArray();
        auto* input = camera ? microphone : source;
        if (camera)
            input->addItem("Microphone off", "off");
        input->addItem(camera ? "System default" : "Default microphone", "default");
        for (const QJsonValue value : names)
            input->addItem(value["name"].toString() + (value["muted"].toBool() ? " (muted)" : ""),
                           value["id"].toString());
        if (camera)
            for (const QJsonValue value : data["cameras"].toArray())
                source->addItem(value["name"].toString(), value["id"].toString());
        source->setCurrentIndex(
            qMax(0, source->findData(previous[camera ? "camera" : "voice"].toString())));
        if (camera)
            input->setCurrentIndex(qMax(0, input->findData(previous["sound"].toString("default"))));
        source->setEnabled(source->count() > 0);
        connect(source, &QComboBox::activated, this, [this] { listen(); });
        listen();
    }
    void toggle() {
        if (waiting) {
            session.send("stop");
            record->setEnabled(false);
            return;
        }
        if (auto active = Session::probe(); active && !active->over()) {
            message->setText("A recording is already running.");
            Delivery::detach(QCoreApplication::applicationFilePath(), {"--indicator", "--controls"});
            return;
        }
        waiting = true;
        release();
        auto previous = recalled("devices");
        previous[camera ? "camera" : "voice"] = device;
        if (camera)
            previous["sound"] = microphone->currentData().toString();
        recall("devices", previous);
        record->setEnabled(false);
        source->setEnabled(false);
        microphone->setEnabled(false);
        message->setText("Starting…");
        QStringList args{"record", "--no-indicator", "--sound", "off"};
        if (camera)
            args << "--camera-only" << device << "--viewfinder" << "--mic"
                 << microphone->currentData().toString();
        else
            args << "--mic-only" << device;
        job.start(Delivery::cli(), args);
        session.open(10000);
    }
    void refresh() {
        const auto& state = session.status();
        if (!state.live())
            return;
        if (closing) {
            session.send("stop");
            return;
        }
        clock->setText(timeText(state.ms));
        record->setText("Stop");
        record->setAccessibleName("Stop");
        record->setEnabled(true);
        pause->setText(state.state == Status::Paused ? "Resume" : "Pause");
        pause->show();
        message->setText(state.notice);
        if (!camera)
            view->push(qBound(0., state.micLevel, 1.));
        else if (state.state == Status::Recording) {
            QImage fresh(viewPath);
            if (!fresh.isNull()) {
                view->picture = fresh;
                view->update();
            }
        }
    }
    void finished(int code) {
        session.close();
        waiting = false;
        if (closing) {
            close();
            return;
        }
        const auto last = QString::fromUtf8(job.readAllStandardError()).trimmed().section('\n', -1);
        record->setText("Record");
        record->setAccessibleName("Record");
        source->setEnabled(true);
        microphone->setEnabled(true);
        pause->hide();
        listen();
        if (!code) {
            const auto file =
                QString::fromUtf8(job.readAllStandardOutput()).trimmed().section('\n', -1);
            if (QFileInfo(file).isFile())
                recall("last", {{"file", file}, {"ms", session.status().ms}});
        }
        if (code)
            message->setText(last.isEmpty() ? "Could not record this device" : last);
    }

  public:
    explicit DeviceWindow(bool camera) : camera(camera) {
        setWindowTitle(camera ? "Camera" : "Voice recorder");
        setWindowIcon(QIcon::fromTheme(camera ? "camera-web" : "audio-input-microphone"));
        setStyleSheet(R"(
            QWidget{font:15px "Adwaita Sans";color:#f2f4f6;}
            QComboBox{background:transparent;border:0;}
            QComboBox QAbstractItemView{background:#242931;color:#f6f9ff;selection-background-color:#355c79;selection-color:white;border:0;outline:0;}
            QComboBox QAbstractItemView::item{padding:7px;}
            QLabel#device{color:#bbc7d5;font-size:13px;}
            QLabel#time{font:24px "Adwaita Sans";}
            QLabel#status{font:14px "Adwaita Sans";color:#f9e888;}
        )");
        auto colors = palette();
        colors.setColor(QPalette::Window, QColor("#1b1e23"));
        setPalette(colors);
        auto* body = new QVBoxLayout(this);
        body->setContentsMargins(24, 21, 24, 15);
        body->setSpacing(12);
        auto* select = new QGridLayout;
        select->setVerticalSpacing(2);
        select->setHorizontalSpacing(16);
        auto addSource = [&](Choice* field, const QString& role, int column) {
            auto* label = new QLabel(role);
            label->setObjectName("device");
            label->setIndent(8);
            label->setBuddy(field);
            field->setAccessibleName(role);
            select->addWidget(label, 0, column);
            select->addWidget(field, 1, column);
            select->setColumnStretch(column, 1);
        };
        source = new Choice(this);
        microphone = new Choice(this);
        if (camera)
            source->setPlaceholderText("No camera found");
        addSource(source, camera ? "Camera" : "Microphone", 0);
        if (camera)
            addSource(microphone, "Microphone", 1);
        else
            microphone->hide();
        body->addLayout(select);
        view = new View(this);
        view->camera = camera;
        body->addWidget(view, 1);
        clock = new QLabel("00:00");
        clock->setObjectName("time");
        clock->setAlignment(Qt::AlignCenter);
        body->addWidget(clock);
        message = new QLabel;
        message->setObjectName("status");
        message->setAlignment(Qt::AlignCenter);
        message->setWordWrap(true);
        message->setTextFormat(Qt::PlainText);
        body->addWidget(message);
        auto* commands = new QHBoxLayout;
        commands->addStretch();
        record = new Tap(this, "Record", [this](QPainter& p, const Tap& t) {
            const double y = t.height() / 2. + t.back(p);
            if (!t.isEnabled())
                p.setOpacity(.4);
            if (waiting)
                drawBox(p, {11, y - 8, 16, 16}, blue, 3);
            else
                drawDot(p, {19, y}, 10, blue);
            drawText(p, {41, y}, t.text(), 18, ink, firm);
        });
        record->setFixedSize(124, 46);
        record->setEnabled(false);
        pause = Tap::action(this, "Pause", {}, Tap::Plain);
        pause->setFixedSize(94, 46);
        pause->hide();
        commands->addWidget(record);
        commands->addWidget(pause);
        commands->addStretch();
        body->addLayout(commands);
        connect(record, &Tap::clicked, this, [this] { toggle(); });
        connect(pause, &Tap::clicked, this, [this] { session.send("toggle-pause"); });
        connect(&job, &QProcess::finished, this,
                [this](int code, QProcess::ExitStatus) { finished(code); });
        connect(&job, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                finished(1);
        });
        connect(&preview, &QProcess::readyReadStandardOutput, this, [this] { showInput(); });
        connect(&preview, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                message->setText("Preview unavailable");
        });
        connect(&preview, &QProcess::finished, this, [this](int code, QProcess::ExitStatus how) {
            if (!waiting && how == QProcess::NormalExit && code)
                message->setText(this->camera ? "Camera unavailable" : "Microphone unavailable");
        });
        connect(&session, &Session::changed, this, [this] { refresh(); });
        connect(&session, &Session::missing, this, [this] {
            message->setText("The recorder did not respond.");
            if (job.state() == QProcess::Running)
                job.terminate();
        });
        setMinimumSize(402, 270);
        if (!camera)
            setMaximumSize(690, 410);
        else
            setMaximumSize(1060, 780);
        resize(camera ? QSize(764, 586) : QSize(540, 314));
        new Ring(this);
        record->setFocusPolicy(Qt::StrongFocus);
        devices(this, [this](QJsonObject data) {
            populate(data);
            if (record->isEnabled())
                record->setFocus();
        });
    }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Escape)
            close();
        if (e->key() == Qt::Key_Space && !e->isAutoRepeat() && record->isEnabled())
            toggle();
    }
    void closeEvent(QCloseEvent* event) override {
        closing = true;
        release();
        if (waiting) {
            event->ignore();
            session.send("stop");
        } else
            event->accept();
    }
};
} // namespace
int recordDevice(bool camera) {
    QApplication::setQuitOnLastWindowClosed(true);
    QGuiApplication::setDesktopFileName(camera ? "org.lunarsolar.Solar.Camera" : "org.lunarsolar.Solar.Voice");
    DeviceWindow pane(camera);
    pane.show();
    return QApplication::exec();
}
} // namespace shutter
