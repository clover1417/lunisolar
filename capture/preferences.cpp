#include "preferences.h"
#include "../gui/palette.h"
#include "kit.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QScopedValueRollback>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMouseEvent>
#include <QTreeWidget>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVariantAnimation>
#include <algorithm>

namespace shutter {
namespace {
QPalette settingsPalette(bool viewer) {
    QPalette p = QApplication::palette();
    const auto foreground = viewer ? lunar::bright : look::ink;
    const auto muted = viewer ? lunar::soft : look::muted;
    p.setColor(QPalette::Window, viewer ? lunar::panel : look::panel);
    p.setColor(QPalette::Base, viewer ? lunar::canvas : look::bg);
    p.setColor(QPalette::AlternateBase, viewer ? lunar::header : look::field);
    p.setColor(QPalette::Button, viewer ? lunar::raised : look::hover);
    p.setColor(QPalette::Highlight, viewer ? lunar::accent : look::blue);
    p.setColor(QPalette::HighlightedText, viewer ? lunar::canvas : look::dark);
    p.setColor(QPalette::BrightText, viewer ? lunar::destructive : look::caution);
    p.setColor(QPalette::PlaceholderText, muted);
    p.setColor(QPalette::Mid, viewer ? lunar::edge : look::edge);
    p.setColor(QPalette::Midlight, muted);
    p.setColor(QPalette::Shadow, viewer ? QColor(Qt::black) : look::shade);
    for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText}) {
        p.setColor(role, foreground);
        p.setColor(QPalette::Disabled, role, viewer ? lunar::soft : look::quiet);
    }
    return p;
}

QString theme(const QPalette& p) {
    return QStringLiteral(R"(
QWidget { color:%10; font:%11px "%12"; }
QWidget:disabled { color:%13; }
QFrame#paper, QStackedWidget, QScrollArea, QWidget#rows { background:%3; border:none; }
QTreeWidget { background:%4; border:none; outline:none; }
QTreeWidget::item { padding:0 4px 0 0; }
QTreeWidget::item:selected { color:%5; background:%6; }
QTreeWidget::item:hover, QToolButton:hover, QPushButton:hover, QComboBox:hover { background:%6; }
QPushButton, QToolButton, QLineEdit, QDoubleSpinBox, QComboBox {
    background:transparent; border:none; border-bottom:1px solid transparent; padding:5px 8px;
}
QLineEdit, QDoubleSpinBox, QComboBox:editable { background:%7; selection-background-color:%5; selection-color:%4; }
QDoubleSpinBox[percentage="true"] {background:transparent;}
QDoubleSpinBox[percentage="true"]:hover, QDoubleSpinBox[percentage="true"]:focus {background:%7;}
QLineEdit#search { placeholder-text-color:%14; background:transparent; padding-left:1px; }
QComboBox QLineEdit { background:transparent; padding:0; border:0; }
QDoubleSpinBox::up-button, QDoubleSpinBox::down-button {width:24px; border:0; background:transparent;}
QDoubleSpinBox::up-button:hover, QDoubleSpinBox::down-button:hover {background:%6;}
QDoubleSpinBox::up-arrow, QDoubleSpinBox::down-arrow {image:none;}
QComboBox::drop-down { border:0; width:20px; }
QComboBox::down-arrow { image:none; }
QComboBox QAbstractItemView { background:%7; selection-background-color:%6; selection-color:%5; outline:none; border:none; }
QComboBox QAbstractItemView::item { min-height:30px; padding:0 8px; }
QToolButton:focus, QPushButton:focus, QLineEdit:focus, QComboBox:focus, QDoubleSpinBox:focus { border-bottom-color:%5; }
QPushButton#apply:enabled, QLabel#binding:enabled { color:%5; font-weight:600; }
QPushButton:pressed, QToolButton:pressed {background:%8;}
QLabel#heading {font-size:%1px; font-weight:600;}
QLabel#help, QLabel#problem {font-size:%2px;}
QLabel#problem {color:%9;}
QScrollBar:vertical { background:transparent; width:6px; }
QScrollBar::handle:vertical { background:%8; min-height:26px; }
QScrollBar::handle:vertical:hover {background:%5;}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {height:0;}
)")
        .arg(look::title).arg(look::tiny)
        .arg(p.window().color().name(), p.base().color().name(), p.highlight().color().name(),
             p.button().color().name(), p.alternateBase().color().name(), p.mid().color().name(),
             p.brightText().color().name(), p.windowText().color().name())
        .arg(look::small)
        .arg(look::family, p.color(QPalette::Disabled, QPalette::Text).name(),
             p.placeholderText().color().name());
}

class Sections final : public QTreeWidget {
    const QPalette colors;
  public:
    explicit Sections(const QPalette& theme) : colors(theme) {
        setHeaderHidden(true);
        setExpandsOnDoubleClick(false);
        setIndentation(look::title);
        setIconSize({look::title, look::title});
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        setAccessibleName("Settings sections");
        setObjectName("sections");
    }

  private:
    void drawBranches(QPainter* p, const QRect& rect, const QModelIndex& index) const override {
        p->save();
        const int x = rect.right() - indentation() / 2 + 1, y = rect.center().y();
        if (index.parent().isValid()) {
            const auto next = indexBelow(index);
            p->setPen(colors.mid().color());
            p->drawLine(x, rect.top(), x, next.parent() == index.parent() ? rect.bottom() + 1 : y);
            p->drawLine(x, y, rect.right(), y);
        } else {
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(QPen(colors.midlight(), look::iconLine, Qt::SolidLine, Qt::RoundCap,
                           Qt::RoundJoin));
            p->translate(x, y);
            if (isExpanded(index))
                p->rotate(90);
            p->drawPolyline(QPolygonF{{-2, -4}, {2, 0}, {-2, 4}});
        }
        p->restore();
    }
    void mousePressEvent(QMouseEvent* e) override {
        auto* group = itemAt(e->position().toPoint());
        if (e->button() == Qt::LeftButton && group && !group->parent()) {
            group->setExpanded(!group->isExpanded());
            return;
        }
        QTreeWidget::mousePressEvent(e);
    }
    void keyPressEvent(QKeyEvent* e) override {
        auto* group = currentItem();
        if (group && !group->parent() &&
            (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space)) {
            if (!e->isAutoRepeat())
                group->setExpanded(!group->isExpanded());
            return;
        }
        QTreeWidget::keyPressEvent(e);
    }
};

QIcon symbol(const QString& name, const QColor& tint = {}) {
    QImageReader reader(":/look/" + name + ".svg");
    reader.setScaledSize({64, 64});
    auto image = reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {};
    if (tint.isValid()) {
        QPainter brush(&image);
        brush.setCompositionMode(QPainter::CompositionMode_SourceIn);
        brush.fillRect(image.rect(), tint);
    }
    const auto pixmap = QPixmap::fromImage(image);
    QIcon icon(pixmap);
    icon.addPixmap(pixmap, QIcon::Selected);
    icon.addPixmap(pixmap, QIcon::Disabled);
    return icon;
}

class Choice final : public QComboBox {
    const QColor arrow;
  public:
    explicit Choice(const QPalette& theme) : arrow(theme.midlight().color()) {
        setView(new QListView);
        setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        setFocusPolicy(Qt::StrongFocus);
    }
    void wheelEvent(QWheelEvent* event) override { event->ignore(); }
    void paintEvent(QPaintEvent* event) override {
        QComboBox::paintEvent(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(arrow, look::iconLine, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.translate(width() - 15, height() / 2.);
        p.drawPolyline(QPolygonF{{-4, -2}, {0, 2}, {4, -2}});
    }
};

class SettingsSearch final : public QLineEdit {
    bool composing = false;
    QString visibleQuery;
    std::function<void(const QString&)> filter;

    void publish(const QString& value) {
        if (visibleQuery == value)
            return;
        visibleQuery = value;
        filter(value);
    }

    void inputMethodEvent(QInputMethodEvent* event) override {
        const QScopedValueRollback guard(composing, true);
        QLineEdit::inputMethodEvent(event);
        // Preedit is visible at the caret but intentionally absent from QLineEdit::text().
        publish(text().insert(cursorPosition(), event->preeditString()));
    }

  public:
    explicit SettingsSearch(std::function<void(const QString&)> filter) : filter(std::move(filter)) {
        connect(this, &QLineEdit::textChanged, this, [this](const QString& value) {
            if (!composing)
                publish(value);
        });
    }
    bool hasQuery() const { return !visibleQuery.isEmpty(); }
    void clearQuery() {
        if (hasFocus())
            QGuiApplication::inputMethod()->reset();
        clear();
        publish({});
    }
};

class Number final : public QDoubleSpinBox {
    const QColor arrow;
  public:
    explicit Number(const QPalette& theme) : arrow(theme.midlight().color()) {}

  private:
    QString textFromValue(double v) const override {
        if (suffix() == " %" && v == qRound(v))
            return locale().toString(qRound(v));
        return QDoubleSpinBox::textFromValue(v);
    }
    void paintEvent(QPaintEvent* event) override {
        QDoubleSpinBox::paintEvent(event);
        if (buttonSymbols() == QAbstractSpinBox::NoButtons)
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(arrow, look::iconLine, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.translate(width() - 12, height() / 2.);
        painter.drawPolyline(QPolygonF{{-3.5, -4}, {0, -7.5}, {3.5, -4}});
        painter.drawPolyline(QPolygonF{{-3.5, 4}, {0, 7.5}, {3.5, 4}});
    }
    void wheelEvent(QWheelEvent* event) override { event->ignore(); }
};

class Flag final : public QCheckBox {
    const QPalette colors;
    QVariantAnimation travel;
    qreal position;

  public:
    Flag(const QString& label, bool checked, const QPalette& theme, const bool& motion)
        : QCheckBox(label), colors(theme), position(checked ? 1 : 0) {
        setChecked(checked);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setCursor(Qt::PointingHandCursor);
        travel.setEasingCurve(QEasingCurve::OutCubic);
        connect(&travel, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
            position = value.toReal();
            update();
        });
        connect(this, &QCheckBox::toggled, this, [this, &motion](bool on) {
            travel.stop();
            travel.setDuration(motion ? look::fade : 0);
            travel.setStartValue(position);
            travel.setEndValue(on ? 1. : 0.);
            travel.start();
        });
    }
    QSize sizeHint() const override { return {fontMetrics().horizontalAdvance(text()) + 60, 34}; }
    bool hitButton(const QPoint& p) const override { return rect().contains(p); }
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            if (!event->isAutoRepeat())
                click();
            return;
        }
        QCheckBox::keyPressEvent(event);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool focused = hasFocus() && window()->testAttribute(Qt::WA_KeyboardFocusChange);
        const auto accent = colors.highlight().color();
        p.setPen(underMouse() || focused ? accent : palette().color(QPalette::WindowText));
        p.drawText(rect().adjusted(0, 0, -52, 0), Qt::AlignLeft | Qt::AlignVCenter, text());
        p.translate(width() - 48, height() / 2.);
        if (focused) {
            p.setPen(QPen(accent, 1.5));
            p.drawRoundedRect(QRectF(1, -14, 46, 28), 14, 14);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(isChecked() ? accent : colors.mid().color());
        p.drawRoundedRect(QRectF(4, -11, 40, 22), 11, 11);
        p.setBrush(isChecked() ? colors.highlightedText() : colors.windowText());
        p.drawEllipse(QPointF(15 + 18 * position, 0), 8, 8);
    }
};

QString title(const QString& key) {
    static const QMap<QString, QString> names{
        {"hold_ms", "Print hold time"},
        {"on_click", "Notification action"},
        {"notification", "Notifications"},
        {"clipboard", "Copy screenshots"},
        {"animation", "Animations"},
        {"cursor", "Show pointer"},
        {"fps", "Frame rate"},
        {"source", "Source"},
        {"sound", "Computer sound"},
        {"sound_apps", "Applications"},
        {"microphone", "Microphone"},
        {"camera", "Camera"},
        {"camera_box", "Position and width"},
        {"camera_shape", "Camera shape"},
        {"camera_mirror", "Mirror camera"},
        {"quality", "Quality"},
        {"codec", "Codec"},
        {"format", "Format"},
        {"color", "Color sampling"},
        {"encoder", "Encoder"},
        {"scale", "Output height"},
        {"hdr", "Record HDR"},
        {"controls", "Show controls"},
        {"frame", "Recording outline"},
        {"keep_awake", "Keep screen awake"},
        {"limit_seconds", "Stop after"},
        {"limit_mb", "File size limit"},
        {"countdown", "Countdown"},
        {"tracks", "Sound tracks"},
        {"audio_codec", "Audio codec"},
        {"sound_volume", "Computer volume"},
        {"microphone_volume", "Microphone volume"},
        {"record.directory", "Recordings"},
        {"capture.directory", "Screenshots"},
        {"record.filename", "Recording name"},
        {"capture.filename", "Screenshot name"},
        {"app_folders", "Folder per app"},
        {"replay_autostart", "Start replay with Print service"},
        {"replay_on_battery", "Start on battery"},
        {"replay_seconds", "Replay length"},
        {"replay_storage", "Storage"},
        {"background", "Background color"},
        {"slideshow_seconds", "Slideshow interval"},
        {"image_cache_mib", "Image cache"},
        {"speed", "Default speed"},
        {"volume", "Default volume"},
        {"repeat", "Loop playback"},
        {"subtitles", "Show subtitles"},
        {"subtitle_language", "Subtitle languages"},
        {"audio_language", "Audio languages"},
        {"stream_height", "Stream height"},
        {"hardware_decoding", "Hardware decoding"}};
    auto name = names.value(key, names.value(key.section('.', 1)));
    if (name.isEmpty()) {
        name = key.section('.', -1).replace('_', ' ');
        if (!name.isEmpty())
            name[0] = name[0].toUpper();
    }
    return name;
}
QString pretty(const QString& token) {
    static const QMap<QString, QString> words{{"auto", "Automatic"},
                                              {"auto-safe", "Automatic (safe)"},
                                              {"apps", "Selected apps"},
                                              {"system", "All applications"},
                                              {"window pick", "Choose a window"},
                                              {"round", "Circle"},
                                              {"no", "Disabled"},
                                              {"h264", "H.264"},
                                              {"hevc", "HEVC"},
                                              {"av1", "AV1"},
                                              {"mp4", "MP4"},
                                              {"mkv", "MKV"},
                                              {"mov", "MOV"},
                                              {"webm", "WebM"},
                                              {"aac", "AAC"},
                                              {"opus", "Opus"},
                                              {"420", "4:2:0"},
                                              {"444", "4:4:4"},
                                              {"open", "Open"},
                                              {"reveal", "Show in folder"},
                                              {"edit", "Edit"},
                                              {"mix", "Mix only"},
                                              {"separate", "Mix and separate"},
                                              {"display", "Match display"},
                                              {"content", "Follow content"}};
    if (words.contains(token))
        return words[token];
    auto result = token;
    if (!result.isEmpty())
        result[0] = result[0].toUpper();
    return result;
}

QString plain(const QJsonValue& value) {
    if (value.isArray())
        return value.toVariant().toStringList().join(", ");
    return value.toVariant().toString();
}

struct Group {
    QString app, name, icon;
    QStringList keys;
};

QList<Group> groups() {
    return {
        {"lunar",
         "Viewer",
         "image",
         {"viewer.animation", "viewer.background", "viewer.slideshow_seconds",
          "viewer.image_cache_mib"}},
        {"lunar",
         "Playback",
         "play",
         {"playback.volume", "playback.speed", "playback.repeat", "playback.subtitles",
          "playback.subtitle_language", "playback.audio_language", "playback.stream_height",
          "playback.hardware_decoding"}},
        {"solar",
         "Screenshots",
         "screenshot",
         {"capture.clipboard", "capture.notification", "capture.on_click", "capture.hold_ms",
          "capture.cursor", "capture.animation"}},
        {"solar",
         "Recording",
         "screen",
         {"record.source", "record.fps", "record.quality", "record.format", "record.scale",
          "record.cursor", "record.countdown"}},
        {"solar",
         "Sound",
         "sound",
         {"record.sound", "record.sound_apps", "record.sound_volume", "record.microphone",
          "record.microphone_volume", "record.tracks", "record.audio_codec"}},
        {"solar",
         "Camera",
         "camera",
         {"record.camera", "record.camera_box", "record.camera_shape", "record.camera_mirror"}},
        {"solar",
         "Encoding",
         "disk",
         {"record.codec", "record.encoder", "record.color", "record.hdr"}},
        {"solar",
         "Controls",
         "options",
         {"record.controls", "record.frame", "record.keep_awake", "record.limit_seconds",
          "record.limit_mb"}},
        {"solar",
         "Instant replay",
         "replay",
         {"record.replay_seconds", "record.replay_storage", "record.replay_autostart",
          "record.replay_on_battery"}},
        {"solar",
         "Files",
         "folder",
         {"capture.directory", "capture.filename", "record.directory", "record.filename",
          "record.app_folders"}},
    };
}

QStringList presets(const QString& key) {
    if (key == "record.fps")
        return {"display", "content", "24",  "25",  "30",  "48", "50",
                "60",      "90",      "120", "144", "165", "240"};
    if (key == "record.source")
        return {"screen", "window pick", "camera", "audio"};
    if (key == "record.sound")
        return {"system", "apps", "off"};
    if (key == "record.microphone")
        return {"off", "default"};
    if (key == "record.camera")
        return {"off"};
    if (key == "capture.on_click")
        return {"open", "edit", "reveal"};
    if (key == "playback.hardware_decoding")
        return {"auto-safe", "auto", "no"};
    return {};
}

QString suffix(const QString& key) {
    if (key.endsWith("volume"))
        return " %";
    if (key.endsWith("hold_ms"))
        return " ms";
    if (key.endsWith("_mb"))
        return " MB";
    if (key.endsWith("_mib"))
        return " MiB";
    if (key.endsWith("speed"))
        return "×";
    if (key.endsWith("height"))
        return " px";
    if (key.endsWith("seconds") || key.endsWith("countdown"))
        return " s";
    return {};
}

class Preferences final : public QWidget {
    QString program;
    QMap<QString, QString> edits;
    QSet<QString> resets;
    QMap<QString, QJsonObject> entries;
    QLabel *hint, *heading;
    SettingsSearch* search;
    Sections* sections;
    QStackedWidget* pages;
    QMap<QTreeWidgetItem*, QScrollArea*> sectionPages;
    QTreeWidgetItem* beforeSearch = nullptr;
    QMap<QWidget*, QString> searchable;
    QMap<QString, QToolButton*> revert;
    QMap<QString, QComboBox*> devices;
    QPushButton* apply;
    std::function<void()> saved;
    QPointer<QWidget> previous;
    QFrame* paper;
    QColor accent;
    bool motion = true, saving = false, applying = false;
    bool askedDevices = false;
    QString initial;

    void status(const QString& text, bool error = false) {
        const QString style = error ? "problem" : "help";
        if (hint->objectName() != style) {
            hint->setObjectName(style);
            hint->style()->unpolish(hint);
            hint->style()->polish(hint);
        }
        hint->setText(text);
        hint->setVisible(!text.isEmpty());
    }
    void setMotion(bool enabled) {
        motion = enabled && style()->styleHint(QStyle::SH_Widget_Animate, nullptr, this);
        sections->setAnimated(motion);
    }
    using Reply = std::function<void(QByteArray, QString)>;
    void request(const QStringList& args, Reply done) {
        auto* process = new QProcess(qApp);
        auto* timer = new QTimer(process);
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, process, &QProcess::kill);
        auto finish = [process, timer, done](bool ok) {
            if (process->property("complete").toBool())
                return;
            process->setProperty("complete", true);
            QString error;
            if (!ok) {
                error = QString::fromUtf8(process->readAllStandardError()).trimmed();
                if (error.isEmpty())
                    error =
                        timer->isActive() ? process->errorString() : "Settings request timed out";
            }
            timer->stop();
            done(process->readAllStandardOutput(), error);
        };
        connect(process, &QProcess::finished, this,
                [finish](int code, QProcess::ExitStatus result) {
                    finish(code == 0 && result == QProcess::NormalExit);
                });
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                finish(false);
        });
        connect(process, &QProcess::errorOccurred, process,
                [process](QProcess::ProcessError error) {
                    if (error == QProcess::FailedToStart)
                        process->deleteLater();
                });
        timer->start(5000);
        process->start(program, args);
    }

    QString pending(const QString& key) const {
        const auto data = entries.value(key);
        return edits.value(key, plain(data[resets.contains(key) ? "default" : "value"]));
    }
    void syncSound() {
        if (auto* apps = findChild<QLineEdit*>("record.sound_apps")) {
            const bool active = pending("record.sound") == "apps";
            apps->setEnabled(active);
            if (auto* label = apps->parentWidget()->findChild<QLabel*>())
                label->setEnabled(active);
        }
    }
    void commit() {
        if (!apply->isEnabled() || saving)
            return;
        if (auto* editor = focusWidget())
            editor->clearFocus();
        if (edits.isEmpty() && resets.isEmpty())
            return void(close());
        if ((edits.contains("record.sound") || edits.contains("record.sound_apps") ||
             resets.contains("record.sound_apps")) &&
            pending("record.sound") == "apps" &&
            pending("record.sound_apps").remove(',').trimmed().isEmpty()) {
            search->clearQuery();
            const auto matches = sections->findItems("Sound", Qt::MatchExactly | Qt::MatchRecursive);
            if (!matches.isEmpty())
                sections->setCurrentItem(matches.first());
            if (auto* apps = findChild<QLineEdit*>("record.sound_apps"))
                apps->setFocus();
            status("Select at least one application.", true);
            return;
        }
        saving = true;
        paper->setEnabled(false);
        status("Saving…");
        QStringList args{"config"};
        if (resets.isEmpty()) {
            args << "set";
        } else {
            args << "unset" << resets.values();
            if (!edits.isEmpty())
                args << "--set";
        }
        for (auto i = edits.cbegin(); i != edits.cend(); ++i)
            args << i.key() << i.value();
        request(args, [this](QByteArray, QString error) {
            saving = false;
            if (!error.isEmpty()) {
                paper->setEnabled(true);
                status(error, true);
                return;
            }
            if (saved)
                saved();
            close();
        });
    }
    void change(const QString& key, const QString& value) {
        if (applying)
            return;
        resets.remove(key);
        if (value == plain(entries[key]["value"]))
            edits.remove(key);
        else
            edits[key] = value;
        if (key == "record.sound")
            syncSound();
        if (key == (initial == "Viewer" ? "viewer.animation" : "capture.animation"))
            setMotion(value == "true");
        const bool different = value != plain(entries[key]["default"]);
        revert[key]->setProperty("changed", different);
        revert[key]->setIcon(different ? resetIcon : QIcon{});
        status({});
    }
    QIcon resetIcon;
    void hintFor(QWidget* object, const QString& key) {
        object->setProperty("preference", key);
        object->installEventFilter(this);
    }
    bool eventFilter(QObject* obj, QEvent* event) override {
        const auto key = obj->property("preference").toString();
        if (!key.isEmpty()) {
            if (event->type() == QEvent::FocusIn || event->type() == QEvent::Enter) {
                revert[key]->setIcon(resetIcon);
            }
            if (event->type() == QEvent::Leave || event->type() == QEvent::FocusOut) {
                auto* b = revert[key];
                if (!b->property("changed").toBool() && !b->underMouse() && !b->hasFocus())
                    b->setIcon({});
            }
        }
        return QWidget::eventFilter(obj, event);
    }
    QWidget* option(const QString& key, const QString& value, QHBoxLayout* line,
                    std::function<void(QString)>& display) {
        const auto entry = entries[key];
        const auto type = entry["type"].toString();
        auto put = [this, key](const QString& text) { change(key, text); };
        if (type == "flag") {
            auto* toggle = new Flag(title(key), value == "true", palette(), motion);
            connect(toggle, &QCheckBox::toggled, this,
                    [put](bool on) { put(on ? "true" : "false"); });
            display = [toggle](QString v) { toggle->setChecked(v == "true"); };
            if (key == "record.hdr" && entry["help"].toString().contains("unsupported") &&
                !toggle->isChecked())
                toggle->setEnabled(false);
            return toggle;
        }

        auto* name = new QLabel(title(key));
        name->setWordWrap(true);
        name->setMinimumWidth(100);
        line->addWidget(name, 4);
        if (type == "whole" || type == "number") {
            auto* spin = new Number(palette());
            spin->setDecimals(type == "whole" ? 0 : 2);
            spin->setRange(entry["min"].toDouble(), entry["max"].toDouble());
            spin->setSingleStep(key == "playback.speed" ? .1 : 1.);
            spin->setValue(value.toDouble());
            spin->setKeyboardTracking(false);
            if (key.contains("limit") || key.endsWith("countdown"))
                spin->setSpecialValueText("Off");
            if (key.endsWith("height"))
                spin->setSpecialValueText("Automatic");
            spin->setSuffix(suffix(key));
            if (!key.endsWith("volume"))
                spin->setMinimumWidth(96);
            connect(spin, &QDoubleSpinBox::valueChanged, this,
                    [put](double v) { put(QString::number(v, 'g', 12)); });
            display = [spin](QString v) { spin->setValue(v.toDouble()); };
            return spin;
        }
        if (key == "record.camera_box" && !value.contains(',')) {
            auto* box = new QWidget;
            auto* layout = new QHBoxLayout(box);
            layout->setContentsMargins(0, 0, 0, 0);
            auto* corner = new Choice(palette());
            corner->setMinimumWidth(85);
            corner->addItem("Top left", "tl");
            corner->addItem("Top right", "tr");
            corner->addItem("Bottom left", "bl");
            corner->addItem("Bottom right", "br");
            auto* size = new Number(palette());
            size->setKeyboardTracking(false);
            size->setDecimals(0);
            size->setRange(10, 50);
            size->setSuffix(" %");
            size->setFixedWidth(84);
            corner->setAccessibleName("Camera position");
            size->setAccessibleName("Camera width");
            layout->addWidget(corner, 1);
            layout->addWidget(size);
            display = [corner, size](QString v) {
                corner->setCurrentIndex(corner->findData(v.section(' ', 0, 0)));
                size->setValue(v.section(' ', 1).toInt());
            };
            display(value);
            auto update = [put, corner, size] {
                put(corner->currentData().toString() + " " + QString::number(size->value()));
            };
            connect(corner, &QComboBox::activated, this, update);
            connect(size, &QDoubleSpinBox::valueChanged, this, update);
            hintFor(corner, key);
            hintFor(size, key);
            return box;
        }
        const bool fixed = type == "choice";
        const auto options = fixed ? entry["choices"].toVariant().toStringList() : presets(key);
        if (!options.isEmpty()) {
            auto* combo = new Choice(palette());
            combo->setEditable(!fixed);
            combo->setInsertPolicy(QComboBox::NoInsert);
            combo->setMinimumWidth(105);
            for (const auto& opt : options) {
                auto label = pretty(opt);
                if (opt.toInt() > 0 && (key == "record.fps" || key == "record.scale"))
                    label += key == "record.fps" ? " fps" : " px";
                combo->addItem(label, opt);
            }
            display = [combo](QString v) {
                int i = combo->findData(v);
                if (i < 0 && !combo->isEditable()) {
                    i = combo->count();
                    combo->addItem(v, v);
                }
                combo->setCurrentIndex(i);
                if (i < 0)
                    combo->setEditText(v);
            };
            display(value);
            if (key == "record.camera" || key == "record.microphone")
                devices[key] = combo;
            connect(combo, &QComboBox::currentTextChanged, this, [combo, put](const QString& text) {
                int i = combo->findText(text);
                put(i < 0 ? text : combo->itemData(i).toString());
            });
            return combo;
        }
        auto* input = new QLineEdit(value);
        input->setMinimumWidth(102);
        input->setCursorPosition(0);
        if (type == "list" || key.endsWith("_language"))
            input->setPlaceholderText(type == "list" ? "App names, comma separated"
                                                     : "System default");
        if (type == "color") {
            auto* swatch = input->addAction(QIcon{}, QLineEdit::LeadingPosition);
            auto paint = [swatch, line = palette().midlight()](const QString& text) {
                QPixmap chip(32, 32);
                chip.fill(Qt::transparent);
                QPainter p(&chip);
                p.setRenderHint(QPainter::Antialiasing);
                p.setPen(QPen(line, look::iconLine));
                p.setBrush(QColor::isValidColorName(text) ? QColor(text) : QColor(Qt::transparent));
                p.drawEllipse(2, 2, 28, 28);
                p.end();
                swatch->setIcon(QIcon(chip));
            };
            paint(value);
            connect(input, &QLineEdit::textChanged, input, paint);
        }
        if (key.endsWith("directory") && !parentWidget()) {
            auto* browse =
                input->addAction(symbol("icons/folder", accent), QLineEdit::TrailingPosition);
            browse->setToolTip("Choose folder");
            connect(browse, &QAction::triggered, input, [input] {
                auto path = input->text();
                if (path.startsWith("~/"))
                    path.replace(0, 1, QDir::homePath());
                auto chosen = QFileDialog::getExistingDirectory(input, "Choose folder", path);
                if (!chosen.isEmpty())
                    input->setText(chosen);
            });
        }
        display = [input](QString v) { input->setText(v); };
        connect(input, &QLineEdit::textChanged, this, put);
        return input;
    }

    void volume(QHBoxLayout* line, const QString& key, QDoubleSpinBox* spin) {
        spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
        spin->setAlignment(Qt::AlignRight);
        spin->setProperty("percentage", true);
        const auto widest = spin->locale().toString(spin->maximum() - 1, 'f', spin->decimals());
        const auto sample = widest.size() > spin->cleanText().size() ? widest : spin->cleanText();
        spin->setFixedWidth(fontMetrics().horizontalAdvance(sample + spin->suffix()) + 2 * look::barGap);

        auto* slider = new look::Slider(line->parentWidget(), spin->accessibleName());
        slider->setPalette(palette());
        slider->setObjectName("slider." + key);
        slider->setAccessibleDescription(spin->accessibleDescription());
        slider->setRange(qRound(spin->minimum()), qRound(spin->maximum()));
        slider->setUnity(100);
        slider->setValue(qRound(spin->value()));
        slider->setMinimumWidth(look::barGap * 5);
        auto* pair = new QHBoxLayout;
        pair->setSpacing(look::slimGap);
        line->addLayout(pair, 5);
        pair->addWidget(slider, 1);
        pair->addWidget(spin);
        connect(slider, &QAbstractSlider::valueChanged, spin, &QDoubleSpinBox::setValue);
        connect(spin, &QDoubleSpinBox::valueChanged, slider, [slider](double value) {
            const QSignalBlocker block(slider);
            slider->setValue(qRound(value));
            slider->update();
        });
        hintFor(slider, key);
    }

    void row(QVBoxLayout* rows, const QString& key, const QString& category) {
        const auto entry = entries[key];
        const auto label = title(key);
        const auto value = plain(entry["value"]), defaultValue = plain(entry["default"]);
        auto* item = new QWidget;
        item->setMinimumHeight(46);
        auto* line = new QHBoxLayout(item);
        line->setContentsMargins(0, 3, 0, 3);
        line->setSpacing(8);
        std::function<void(QString)> display;
        auto* field = option(key, value, line, display);
        field->setAccessibleName(label);
        field->setAccessibleDescription(entry["help"].toString());
        field->setObjectName(key);
        field->setMinimumHeight(34);
        if (auto* spin = qobject_cast<QDoubleSpinBox*>(field); spin && key.endsWith("volume"))
            volume(line, key, spin);
        else
            line->addWidget(field, 5);
        auto* reset = new QToolButton;
        reset->setFixedSize(30, 30);
        reset->setCursor(Qt::PointingHandCursor);
        reset->setProperty("changed", value != defaultValue);
        reset->setIconSize({17, 17});
        reset->setObjectName("reset." + key);
        reset->setAccessibleName("Reset " + label);
        reset->setToolTip(defaultValue.isEmpty() ? "Reset to default" : "Reset to " + defaultValue);
        if (value != defaultValue)
            reset->setIcon(resetIcon);
        revert[key] = reset;
        line->addWidget(reset);
        connect(reset, &QToolButton::clicked, this, [this, key, display, defaultValue] {
            applying = true;
            display(defaultValue);
            applying = false;
            change(key, defaultValue);
            edits.remove(key);
            resets.insert(key);
        });
        hintFor(item, key);
        hintFor(field, key);
        hintFor(reset, key);
        searchable[item] = category + " " + label + " " + key + " " + entry["help"].toString();
        rows->addWidget(item);
    }

    void loadDevices() {
        if (askedDevices || devices.isEmpty())
            return;
        askedDevices = true;
        request({"record", "list", "--json", "--devices-only"}, [this](QByteArray data, QString) {
            const auto found = QJsonDocument::fromJson(data).object();
            for (auto it = devices.begin(); it != devices.end(); ++it) {
                auto* combo = it.value();
                const bool browsing = combo->hasFocus() || combo->view()->isVisible();
                QSignalBlocker block(combo);
                const auto list = it.key() == "record.camera" ? "cameras" : "microphones";
                const auto value = pending(it.key());
                for (const QJsonValue device : found[list].toArray()) {
                    const auto id = device["id"].toString(), name = device["name"].toString();
                    if (id.isEmpty() || combo->findData(id) >= 0)
                        continue;
                    combo->addItem(name.isEmpty() || combo->findText(name) >= 0 ? id : name, id);
                }
                const int i = combo->findData(value);
                if (i >= 0 && !browsing)
                    combo->setCurrentIndex(i);
            }
        });
    }

    void select(QTreeWidgetItem* item) {
        auto* page = sectionPages.value(item);
        if (!page)
            return;
        const auto title = item->text(0);
        heading->setText(title);
        if (title == "Camera" || title == "Sound")
            loadDevices();
        if (search->hasQuery() && page->graphicsEffect())
            page->setGraphicsEffect(nullptr);
        if (pages->currentWidget() == page)
            return;
        pages->setCurrentWidget(page);
        if (motion && isVisible() && !search->hasQuery()) {
            auto* fade = new QGraphicsOpacityEffect(page);
            page->setGraphicsEffect(fade);
            auto* arrive = new QVariantAnimation(fade);
            arrive->setStartValue(.4);
            arrive->setEndValue(1.);
            arrive->setDuration(look::fade);
            arrive->setEasingCurve(QEasingCurve::OutCubic);
            connect(arrive, &QVariantAnimation::valueChanged, fade,
                    [fade](const QVariant& x) { fade->setOpacity(x.toReal()); });
            connect(arrive, &QVariantAnimation::finished, page, [page, fade] {
                if (page->graphicsEffect() == fade)
                    fade->deleteLater();
            });
            arrive->start();
        }
    }

    int matchPage(QTreeWidgetItem* item, const QString& text) {
        auto* scroll = sectionPages.value(item);
        const auto category = item->text(0);
        int score = category.compare(text, Qt::CaseInsensitive) == 0 ? 5
                  : category.startsWith(text, Qt::CaseInsensitive) ? 3
                                                                    : 0;
        const bool matchApps = category == "Sound" && revert.contains("record.sound_apps") &&
                               searchable.value(revert["record.sound_apps"]->parentWidget())
                                   .contains(text, Qt::CaseInsensitive);
        bool found = false;
        for (auto* row :
             scroll->widget()->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
            const auto key = row->property("preference").toString();
            const bool match = searchable.value(row).contains(text, Qt::CaseInsensitive) ||
                               (matchApps && key == "record.sound");
            row->setVisible(match);
            if (!match)
                continue;
            found = true;
            const auto label = title(key);
            if (label.compare(text, Qt::CaseInsensitive) == 0 ||
                key.compare(text, Qt::CaseInsensitive) == 0)
                score = qMax(score, 4);
            else if (label.startsWith(text, Qt::CaseInsensitive))
                score = qMax(score, 2);
            else if (label.contains(text, Qt::CaseInsensitive))
                score = qMax(score, 1);
        }
        scroll->verticalScrollBar()->setValue(0);
        item->setHidden(!found);
        return found ? score : -1;
    }

    void filter(const QString& query) {
        const auto text = query.trimmed();
        const bool remember = !beforeSearch && !text.isEmpty();
        if (remember)
            beforeSearch = sectionPages.key(static_cast<QScrollArea*>(pages->currentWidget()));
        QTreeWidgetItem* best = nullptr;
        int score = -1;
        sections->setAnimated(false);
        {
            const QSignalBlocker block(sections);
            for (int i = 0; i < sections->topLevelItemCount(); ++i) {
                auto* branch = sections->topLevelItem(i);
                if (remember)
                    branch->setData(0, Qt::UserRole, branch->isExpanded());
                bool found = false;
                for (int j = 0; j < branch->childCount(); ++j) {
                    auto* item = branch->child(j);
                    const int rank = matchPage(item, text);
                    found |= rank >= 0;
                    if (rank > score) {
                        best = item;
                        score = rank;
                    }
                }
                branch->setHidden(!found);
                if (!text.isEmpty())
                    branch->setExpanded(found);
            }
            if (text.isEmpty() && beforeSearch)
                best = beforeSearch;
            sections->setCurrentItem(best);
            if (text.isEmpty() && beforeSearch) {
                for (int i = 0; i < sections->topLevelItemCount(); ++i) {
                    auto* branch = sections->topLevelItem(i);
                    branch->setExpanded(branch->data(0, Qt::UserRole).toBool());
                }
                beforeSearch = nullptr;
            }
        }
        sections->setAnimated(motion);
        if (best)
            select(best);
        else {
            heading->setText("No results");
            pages->setCurrentIndex(0);
        }
    }

    void render(const QJsonArray& data, const KeyList& keys) {
        auto options = groups();
        for (const auto& item : data) {
            const auto entry = item.toObject();
            const auto key = entry["key"].toString(), app = entry["app"].toString();
            if (key.isEmpty() || (app != "lunar" && app != "solar"))
                continue;
            entries[key] = entry;
            if (key == (initial == "Viewer" ? "viewer.animation" : "capture.animation"))
                setMotion(entry["value"].toBool(true));
            const bool known = std::any_of(options.cbegin(), options.cend(), [&](const Group& g) {
                return g.app == app && g.keys.contains(key);
            });
            if (!known) {
                for (auto& group : options) {
                    if (group.app == app) {
                        group.keys.append(key);
                        break;
                    }
                }
            }
        }
        if (!keys.isEmpty())
            options.append({"solar", "Shortcuts", "keyboard", {}});
        QString owner;
        QTreeWidgetItem *branch = nullptr, *start = nullptr;
        for (const auto& group : options) {
            const bool shortcuts = group.name == "Shortcuts";
            if (!shortcuts && !std::any_of(group.keys.cbegin(), group.keys.cend(),
                                           [&](const auto& key) { return entries.contains(key); }))
                continue;
            if (group.app != owner) {
                owner = group.app;
                branch = new QTreeWidgetItem(sections, {pretty(owner)});
                branch->setIcon(0, symbol(owner + "-small"));
                auto font = sections->font();
                font.setPixelSize(look::strong);
                font.setWeight(QFont::DemiBold);
                branch->setFont(0, font);
                branch->setSizeHint(0, {0, 2 * look::title + look::slimGap});
                branch->setTextAlignment(0, Qt::AlignLeft | Qt::AlignVCenter);
            }
            auto* entry = new QTreeWidgetItem(branch, {group.name});
            entry->setIcon(0, symbol("icons/" + group.icon, palette().midlight().color()));
            entry->setTextAlignment(0, Qt::AlignLeft | Qt::AlignVCenter);
            entry->setSizeHint(0, {0, 2 * look::strong});
            auto* page = new QScrollArea;
            page->setWidgetResizable(true);
            page->setFrameShape(QFrame::NoFrame);
            auto* content = new QWidget;
            content->setObjectName("rows");
            auto* rows = new QVBoxLayout(content);
            rows->setContentsMargins(0, 6, 5, 4);
            rows->setSpacing(2);
            const auto category = owner + " " + group.name;
            for (const auto& key : group.keys)
                if (entries.contains(key))
                    row(rows, key, category);
            if (shortcuts) {
                for (const auto& [name, key] : keys) {
                    auto* item = new QWidget;
                    auto* layout = new QHBoxLayout(item);
                    layout->setContentsMargins(0, look::slimGap, 0, look::slimGap);
                    auto* label = new QLabel(name);
                    label->setWordWrap(true);
                    auto binding = key;
                    binding.replace(" + ", "+");
                    auto* value = new QLabel(key.isEmpty() ? "Not set" : binding);
                    value->setObjectName("binding");
                    value->setTextFormat(Qt::PlainText);
                    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
                    value->setEnabled(!key.isEmpty());
                    value->setWordWrap(true);
                    layout->addWidget(label, 2);
                    layout->addWidget(value, 3);
                    rows->addWidget(item);
                    searchable[item] = category + " " + name + " " + key + " " + binding;
                }
            }
            rows->addStretch();
            page->setWidget(content);
            pages->addWidget(page);
            sectionPages[entry] = page;
            if (initial == group.name || !start)
                start = entry;
        }
        if (!start) {
            status("No settings found.", true);
            return;
        }
        syncSound();
        status({});
        start->parent()->setExpanded(true);
        sections->setCurrentItem(start);
        apply->setEnabled(true);
        search->setEnabled(true);
    }

  public:
    Preferences(QWidget* parent, QString page, const KeyList& keys, std::function<void()> onSave)
        : QWidget(parent), saved(std::move(onSave)), initial(page) {
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_NoMousePropagation);
        setFocusPolicy(Qt::StrongFocus);
        setObjectName("preferences");
        const bool lunar = initial == "Viewer";
        setWindowTitle(lunar ? "Lunar Settings" : "Solar Settings");
        program = QApplication::applicationDirPath() + (lunar ? "/lunar" : "/solar");
        setCursor(Qt::ArrowCursor);
        paper = new QFrame(this);
        paper->setObjectName("paper");
        setPalette(settingsPalette(lunar));
        auto face = font();
        face.setFamily(look::family);
        face.setPixelSize(look::small);
        setFont(face);
        accent = palette().highlight().color();
        resetIcon = symbol("icons/undo", accent);
        paper->setStyleSheet(theme(palette()));
        if (parent) {
            previous = parent->focusWidget();
            setGeometry(parent->rect());
        } else {
            setMinimumSize(540, 360);
            setMaximumSize(790, 578);
            resize(754, 558);
        }
        auto* body = new QVBoxLayout(paper);
        body->setContentsMargins(0, 0, 0, 0);
        body->setSpacing(0);
        auto* horizontal = new QHBoxLayout;
        horizontal->setSpacing(0);
        sections = new Sections(palette());
        sections->setFixedWidth(look::title * 3 + fontMetrics().horizontalAdvance("Instant replay") +
                                2 * look::barGap);
        horizontal->addWidget(sections);
        auto* right = new QVBoxLayout;
        right->setContentsMargins(22, 14, 16, 0);
        auto* top = new QHBoxLayout;
        heading = new QLabel("Settings");
        heading->setObjectName("heading");
        top->addWidget(heading, 1);
        search = new SettingsSearch([this](const QString& query) { filter(query); });
        search->setObjectName("search");
        search->setAccessibleName("Search settings");
        search->setPlaceholderText("Search settings");
        search->setFixedWidth(qMin(192, width() / 4));
        search->setClearButtonEnabled(true);
        search->addAction(symbol("icons/search", palette().midlight().color()), QLineEdit::LeadingPosition);
        search->setEnabled(false);
        auto* find = new QShortcut(QKeySequence::Find, this);
        connect(find, &QShortcut::activated, this, [this] {
            search->setFocus();
            search->selectAll();
        });
        top->addWidget(search);
        right->addLayout(top);
        pages = new QStackedWidget;
        pages->addWidget(new QWidget);
        right->addWidget(pages, 1);
        horizontal->addLayout(right, 1);
        body->addLayout(horizontal, 1);
        auto* foot = new QHBoxLayout;
        foot->setContentsMargins(16, 6, 14, 8);
        foot->setSpacing(10);
        hint = new QLabel("Loading…");
        hint->setTextFormat(Qt::PlainText);
        hint->setWordWrap(true);
        hint->setObjectName("help");
        hint->setMinimumHeight(39);
        foot->addWidget(hint, 1);
        foot->addStretch();
        auto* cancel = new QPushButton("Cancel");
        cancel->setObjectName("cancel");
        apply = new QPushButton("Save");
        apply->setObjectName("apply");
        apply->setEnabled(false);
        connect(cancel, &QPushButton::clicked, this, &QWidget::close);
        connect(apply, &QPushButton::clicked, this, &Preferences::commit);
        foot->addWidget(cancel);
        foot->addWidget(apply);
        body->addLayout(foot);
        connect(sections, &QTreeWidget::currentItemChanged, this, &Preferences::select);
        show();
        raise();
        sections->setFocus();
        request({"config", "list", "--json"}, [this, keys](QByteArray bytes, QString error) {
            if (!error.isEmpty())
                status(error, true);
            else
                render(QJsonDocument::fromJson(bytes).array(), keys);
        });
    }
    void closeEvent(QCloseEvent* e) override {
        if (saving)
            return e->ignore();
        if (previous)
            previous->setFocus();
    }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Escape) {
            if (search->hasQuery())
                search->clearQuery();
            else
                close();
        } else if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
            if (e->isAutoRepeat())
                return;
            if (search->hasFocus())
                focusNextChild();
            else if (auto* button = qobject_cast<QAbstractButton*>(focusWidget()))
                button->click();
            else
                commit();
        } else
            QWidget::keyPressEvent(e);
    }
    void resizeEvent(QResizeEvent*) override {
        auto area = rect();
        if (parentWidget()) {
            area.setSize(size().boundedTo({754, 558}));
            area.moveCenter(rect().center());
        }
        paper->setGeometry(area);
    }
    void paintEvent(QPaintEvent*) override {
        if (parentWidget()) {
            auto shade = palette().shadow().color();
            shade.setAlphaF(.54);
            QPainter(this).fillRect(rect(), shade);
        }
    }
};
} // namespace
void openPreferences(QWidget* parent, QString page, const KeyList& keys,
                     std::function<void()> saved) {
    new Preferences(parent, page, keys, std::move(saved));
}
} // namespace shutter
