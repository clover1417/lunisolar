#include "recordpanel.h"
#include "desktop.h"
#include "delivery.h"
#include "devices.h"
#include "kit.h"
#include "library.h"
#include "preferences.h"
#include "session.h"
#include <QApplication>
#include <QComboBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>
#include <QVariantAnimation>

namespace shutter {
using namespace look;
namespace {
const QStringList targets{"screen", "window", "region"};
const QStringList labels{"Screen", "Window", "Region"};
QString preferredMic() {
    const auto source = recalled("inputs")["mic"].toString();
    return source.isEmpty() || source == "off" ? "default" : source;
}
QString panelStyle() {
    return QStringLiteral(R"(
QWidget#recordSide {background:%1;}
QWidget#recordHeader {background:%2;}
QScrollArea, QWidget#recordContent {background:transparent;border:none;}
QScrollBar:vertical {background:transparent;width:6px;}
QScrollBar::handle:vertical {background:%3;min-height:22px;}
QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical {height:0;}
QLabel,QListWidget,QComboBox,QLineEdit {color:%4;border:0;}
QLabel#notice {color:%5;}
QListWidget {background:transparent;outline:0;}
QListWidget::item {padding:9px 5px;}
QListWidget::item:hover {background:%6;}
QListWidget::item:selected {background:%7;color:%8;}
QLineEdit {background:%2;padding:7px;}
QComboBox QAbstractItemView {background:%2;color:%4;selection-background-color:%7;}
QLineEdit:focus {border:1px solid %8;padding:6px;}
)")
        .arg(panel.name(), field.name(), rail.name(), ink.name(), caution.name(), hover.name(),
             active.name(), blue.name());
}
class AppCheck final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                     const QModelIndex& index) override {
        if (event->isPointerEvent())
            return false;
        return QStyledItemDelegate::editorEvent(event, model, option, index);
    }
};
QRect areaOf(const QJsonObject& w) {
    return {w["x"].toInt(), w["y"].toInt(), w["width"].toInt(), w["height"].toInt()};
}
QJsonObject windowAt(QJsonArray list, QPoint at) {
    for (const auto& value : list) {
        const auto w = value.toObject();
        if (areaOf(w).contains(at))
            return w;
    }
    return {};
}
Tap* action(QWidget* owner, const QString& name, const QString& glyph, std::function<void()> call) {
    auto* t = new Tap(owner, name, [glyph](QPainter& p, const Tap& tap) {
        const auto y = tap.height() / 2. + tap.back(p);
        const auto x = glyph.isEmpty() ? 9. : 40.;
        if (!glyph.isEmpty())
            drawIcon(p, glyph, {18, y}, 20, ink);
        drawText(p, {x, y}, fitted(tap.text(), small, thin, tap.width() - x - 30), small, ink);
        drawIcon(p, "right", {tap.width() - 15., y}, 17, muted);
    });
    t->radius = 2;
    t->setFixedHeight(48);
    QObject::connect(t, &QAbstractButton::clicked, t, std::move(call));
    return t;
}
Tap* symbol(QWidget* parent, const QString& name, const QString& glyph, std::function<void()> call) {
    auto* t = new Tap(parent, name, [glyph](QPainter& p, const Tap& t) {
        drawIcon(p, glyph, QRectF(t.rect()).center() + QPointF(0, t.back(p)), 21, ink);
    });
    t->setToolTip(name);
    t->setProperty("keyHint", name == "Back" ? "Back   Esc" : name);
    t->setFixedSize(40, 40);
    QObject::connect(t, &QAbstractButton::clicked, t, std::move(call));
    return t;
}
Tap* command(QWidget* owner, const QString& name, const QString& glyph, const QColor& color,
             std::function<void()> call) {
    auto* t = new Tap(owner, name, [glyph, color](QPainter& p, const Tap& tap) {
        const auto y = tap.height() / 2. + tap.back(p);
        const auto hint = tap.accessibleDescription();
        const auto tone = tap.isEnabled() ? color : quiet;
        const int room = tap.width() - (glyph == "replay" ? 70 : 44);
        const int size = glyph == "play" ? small : text;
        drawIcon(p, glyph, {18, y}, 23, tone);
        drawText(p, {40, y - (hint.isEmpty() ? 0 : 10)}, fitted(tap.text(), size, bold, room),
                 size, tone, bold);
        if (!hint.isEmpty())
            drawText(p, {40, y + 11}, fitted(hint, tiny, thin, room), tiny, muted);
        if (tap.isEnabled() && glyph == "replay")
            drawIcon(p, "play", {tap.width() - 15., y}, 15, tone);
    });
    t->radius = 0;
    t->setFixedHeight(62);
    QObject::connect(t, &QAbstractButton::clicked, t, std::move(call));
    return t;
}
} // namespace
QRect ModeTabs::hit(bool record) const {
    return {center - (record ? 0 : span), top, span, height};
}

void ModeTabs::shade(QPainter& p, QSize size, bool bottom) {
    for (bool low : {false, true}) {
        const bool active = low == bottom;
        const int depth = active ? height + 60 : 72;
        const int edge = low ? size.height() : 0;
        QLinearGradient fade(0, edge, 0, edge + (low ? -depth : depth));
        auto color = look::night;
        color.setAlpha(active ? 238 : 92);
        fade.setColorAt(0, color);
        if (active) {
            color.setAlpha(212);
            fade.setColorAt(.4, color);
        }
        color.setAlpha(0);
        fade.setColorAt(1, color);
        p.fillRect(0, low ? edge - depth : 0, size.width(), depth, fade);
    }
}

void ModeTabs::paint(QPainter& p, bool recording, bool hover, qreal progress) const {
    p.save();
    p.translate(center, top);
    const bool small = span != wide;
    const int gap = span / 2;
    for (bool rec : {false, true}) {
        if (single && rec == recording)
            continue;
        const auto x = rec ? gap : -gap;
        const QColor color = hover && rec != recording ? blue : ink;
        if (small)
            drawIcon(p, rec ? "record" : "screenshot", {double(x), 29}, 21, color);
        else {
            const QString label = rec ? "Record" : "Screenshot";
            const double left = x - (textWidth(label, look::small, firm) + 26) / 2.;
            drawIcon(p, rec ? "record" : "screenshot", {left + 9, 29}, 19, color);
            drawText(p, {left + 26, 29}, label, look::small, color, firm);
        }
    }
    if (!single) {
        const qreal half = small ? 14 : 54 - 14 * progress;
        const qreal x = gap * (2 * progress - 1);
        drawBox(p, {x - half, 49, 2 * half, 3}, blue, 1);
    }
    p.restore();
}
RecordPanel::RecordPanel(QWidget* parent, const Frame& data, QRect chosen, bool motion, ModeTabs layout)
    : QWidget(parent), frame(data), animate(motion && style()->styleHint(QStyle::SH_Widget_Animate)),
      display(frame.display.name), selection(chosen.intersected(frame.display.area)), tabs(layout) {
    setGeometry(parent->rect());
    setMouseTracking(true);
    setCursor(Qt::ArrowCursor);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::StrongFocus);
    mode = selection.isEmpty() ? "screen" : "region";
    saveKey = keys().replay;
    readDefaults();
    side = new QWidget(this);
    side->setObjectName("recordSide");
    qApp->installEventFilter(this);
    side->setFont(textFont(small, thin));
    side->setStyleSheet(panelStyle());
    side->setAttribute(Qt::WA_StyledBackground);
    side->setAttribute(Qt::WA_NoMousePropagation);
    side->setCursor(Qt::ArrowCursor);
    auto* header = new QWidget(side);
    header->setObjectName("recordHeader");
    header->setAttribute(Qt::WA_StyledBackground);
    auto* head = new QLabel(header);
    head->setObjectName("title");
    head->setFont(textFont(strong, bold));
    auto* previous = symbol(header, "Back", "left", [this] { options(); });
    previous->setObjectName("previous");
    previous->move(6, 8);
    auto* close = symbol(header, "Close", "close", [this] { cancel(); });
    close->setObjectName("close");
    auto* gear = symbol(header, "Preferences", "settings", [this] {
        openPreferences(this, "Recording", keys().list(), [this] {
            readDefaults(false);
            options();
        });
    });
    gear->setObjectName("preferencesButton");
    auto* fold = new Tap(side, "Hide panel", [this](QPainter& p, const Tap& t) {
        const double y = t.height() / 2. + t.back(p);
        drawIcon(p, flipped ? "left" : "right", {18, y}, 19, muted);
        drawText(p, {40, y}, t.text(), tiny, muted);
        drawText(p, {t.width() - 9., y}, "F11", tiny, muted, thin, Qt::AlignRight);
    });
    fold->radius = 2;
    connect(fold, &QAbstractButton::clicked, this, [this] {
        collapsed = true;
        arrange();
        setFocus();
    });
    fold->setObjectName("fold");
    viewport = new QScrollArea(side);
    viewport->setWidgetResizable(true);
    viewport->setFrameShape(QFrame::NoFrame);
    viewport->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport->setFocusPolicy(Qt::NoFocus);
    viewport->viewport()->setAutoFillBackground(false);
    slide = new QVariantAnimation(this);
    slide->setDuration(look::slide);
    slide->setEasingCurve(QEasingCurve::OutCubic);
    slide->setEndValue(0);
    connect(slide, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        viewport->move(12 + v.toInt(), viewport->y());
    });
    startButton = command(side, "Record", "record", blue, [this] { record(); });
    startButton->setObjectName("recordStart");
    nowButton = command(side, "Record now", "play", ink, [this] { record(Start::Now); });
    nowButton->setObjectName("recordNow");
    nowButton->setAccessibleDescription("Ctrl+Enter");
    notice = new QLabel(side);
    notice->setObjectName("notice");
    notice->setFont(textFont(tiny, thin));
    notice->setWordWrap(true);
    for (int i = 0; i < 3; ++i) {
        const QString key = targets[i];
        auto* t = new Tap(side, labels[i], [this, key](QPainter& p, const Tap& tap) {
            const auto y = 21. + tap.back(p);
            const auto color = mode == key ? blue : ink;
            if (!tap.isEnabled())
                p.setOpacity(.5);
            drawIcon(p, key, {tap.width() / 2., y}, 24, color, 1.7);
            drawText(p, {tap.width() / 2., y + 27}, tap.text(), tiny, color, thin, Qt::AlignHCenter);
            if (mode == key)
                p.fillRect(12, tap.height() - 2, tap.width() - 24, 2, blue);
        });
        t->radius = 2;
        t->setObjectName(key);
        connect(t, &QAbstractButton::clicked, this, [this, key] { change(key); });
    }
    avoidSelection();
    arrange();
    options();
    devices(this, [this](QJsonObject found) {
        catalog = found;
        if (page == "mic" || page == "sound" || page == "camera" ||
            (page.isEmpty() && (mode == "window" || camera != "off" ||
                                !found["cameras"].toArray().isEmpty() || (mic != "off" && mic != "default") ||
                                found["screens"].toArray().size() > 1)))
            options(page);
    });
    if (auto s = Session::probe(); s && !s->over()) {
        if (s->filming())
            QTimer::singleShot(0, this, [this] { launch({"screen"}); });
        else {
            armedReplay = true;
            options();
        }
    }
    const int free = width() - side->width();
    if (!tabs.center || tabs.single || tabs.span * 2 > free) {
        tabs.span = free < 2 * ModeTabs::wide ? ModeTabs::compact : ModeTabs::wide;
        tabs.center = width() / 2;
        tabs.single = false;
    }
    const int left = flipped ? side->width() : 0;
    if (free >= tabs.span * 2)
        tabs.center = qBound(left + tabs.span, tabs.center, left + free - tabs.span);
    new Ring(this);
}
void RecordPanel::avoidSelection() {
    const auto box = mapBox(selection, rect());
    const int w = std::clamp(width() / 4, 292, 372);
    flipped = mode == "region" && !selection.isEmpty() && box.right() >= width() - w &&
              box.left() > width() - box.right() - 1;
}
void RecordPanel::readDefaults(bool initial) {
    auto all = recordSettings();
    QProcess current;
    current.start(Delivery::cli(), {"config", "list", "--json"});
    if (current.waitForFinished(900)) {
        for (const QJsonValue item : QJsonDocument::fromJson(current.readAllStandardOutput()).array()) {
            auto key = item["key"].toString();
            if (key.startsWith("record."))
                all[key.mid(7)] = item["value"];
        }
    }
    if (initial) {
        const auto saved = all["source"].toString();
        if (selection.isEmpty() && saved.startsWith("window "))
            mode = "window";
        if (selection.isEmpty() && saved.startsWith("region ")) {
            const auto parts = saved.split(QRegularExpression("[ ,x]"));
            if (parts.size() == 5) {
                auto box =
                    QRect(parts[1].toInt(), parts[2].toInt(), parts[3].toInt(), parts[4].toInt());
                if (frame.display.area.contains(box)) {
                    selection = box;
                    mode = "region";
                }
            }
        }
    }
    auto changed = [&](const QString& key) { return initial || defaults[key] != all[key]; };
    if (changed("microphone"))
        mic = all["microphone"].toString("off");
    if (changed("camera")) {
        camera = all["camera"].toString("off");
        if (camera.isEmpty())
            camera = "off";
        lastCamera.clear();
    }
    if (changed("camera_box"))
        cameraBox = all["camera_box"].toString("br 24");
    if (changed("camera_shape"))
        cameraShape = all["camera_shape"].toString("rounded");
    if (changed("camera_mirror"))
        mirror = all["camera_mirror"].toBool();
    if (changed("sound") || changed("sound_apps")) {
        sound = all["sound"].toString("system");
        apps = all["sound_apps"].toVariant().toStringList();
        if (sound == "apps" && apps.isEmpty())
            sound = "off";
    }
    if (changed("cursor"))
        keepPointer = all["cursor"].toBool(true);
    if (changed("countdown"))
        countdown = all["countdown"].toInt(3);
    replaySeconds = all["replay_seconds"].toInt(300);
    defaults = all;
}
void RecordPanel::arrange() {
    const int w = std::min(width(), std::clamp(width() / 4, 292, 372)), h = height();
    const int step = (w - 26) / 3;
    side->setGeometry(sideX(w), 0, w, h);
    side->setVisible(!collapsed && (!drag || dragCanvas != rect()));
    side->findChild<QWidget*>("recordHeader")->setGeometry(0, 0, w, 56);
    side->findChild<Tap*>("close")->move(w - 48, 8);
    auto* prefs = side->findChild<Tap*>("preferencesButton");
    prefs->move(w - 90, 8);
    prefs->setVisible(page.isEmpty() || w >= 332);
    side->findChild<Tap*>("previous")->setVisible(!page.isEmpty());
    const int left = page.isEmpty() ? 20 : 48;
    side->findChild<QLabel*>("title")->setGeometry(left, 0, w - left - (prefs->isHidden() ? 48 : 90), 56);
    side->findChild<Tap*>("fold")->setGeometry(12, h - 50, w - 24, 42);
    for (int i = 0; i < 3; ++i) {
        auto* t = side->findChild<Tap*>(targets[i]);
        t->setGeometry(13 + i * step, 64, step, 68);
        t->setVisible(!armedReplay && page.isEmpty());
    }
    const int y = !armedReplay && page.isEmpty() ? 143 : 63;
    const bool timed = page.isEmpty() && !armedReplay && countdown > 0;
    const int instantWidth = timed ? std::min(150, (w - 30) / 2) : 0;
    startButton->setVisible(page.isEmpty());
    startButton->setGeometry(12, y, w - 24 - instantWidth - (timed ? 6 : 0), 62);
    nowButton->setVisible(timed);
    nowButton->setGeometry(w - 12 - instantWidth, y, instantWidth, 62);
    const int warning = problem.isEmpty() ? 0 : 56;
    const int actionsBottom = page.isEmpty() ? y + 63 : y;
    notice->setGeometry(20, actionsBottom, w - 40, warning);
    const int top = actionsBottom + warning;
    viewport->setGeometry(12, top, w - 24, std::max(0, h - top - 54));
    update();
}
void RecordPanel::refresh() {
    const bool announce = !problem.isEmpty();
    notice->setVisible(announce);
    notice->setText(problem);
    QString hint;
    bool ready = true;
    if (armedReplay)
        hint = "Instant replay is on";
    else if (mode == "region") {
        ready = selection.width() >= 16 && selection.height() >= 16;
        if (!ready)
            hint = "Pick region";
    } else if (mode == "window") {
        ready = !picked.isEmpty() || catalog["windows"].toArray().isEmpty();
        if (!ready)
            hint = "Pick window";
        else if (picked.isEmpty())
            hint = "Pick on start";
    }
    if (hint.isEmpty())
        hint = countdown ? QString("%1 s delay").arg(countdown) : "Start immediately";
    startButton->setAccessibleDescription(hint);
    startButton->setEnabled(armedReplay || (ready && problem.isEmpty()));
    startButton->update();
    nowButton->setEnabled(startButton->isEnabled());
    if (replayButton)
        replayButton->setEnabled(startButton->isEnabled());
    arrange();
    for (const auto& key : targets)
        side->findChild<Tap*>(key)->setEnabled(!armedReplay);
    update();
}
void RecordPanel::change(QString id) {
    if (armedReplay)
        return;
    mode = id;
    picked = {};
    candidate = {};
    if (selection.isEmpty() && mode == "region") {
        const auto limit = frame.display.area;
        const int gap = std::min(width(), height()) / 12;
        auto box = QRect(flipped ? side->width() + gap : gap, std::max(66, gap),
                         width() - side->width() - 2 * gap, height() - std::max(66, gap) - gap);
        selection = QRect(position(box.topLeft()), position(box.bottomRight())).intersected(limit);
    }
    for (const auto& key : targets)
        side->findChild<Tap*>(key)->update();
    options();
}
QString RecordPanel::sourceLabel(const QString& input) const {
    if (input == "sound" && sound != "off") {
        if (sound == "apps")
            return apps.join(", ");
        return sound == "system" ? QString("All applications") : sound;
    }
    if (input == "camera" && camera != "off") {
        for (const QJsonValue device : catalog["cameras"].toArray())
            if (device["id"].toString() == camera)
                return device["name"].toString();
        return camera;
    }
    if (input == "mic" && mic != "off") {
        if (mic == "default")
            return "System default";
        for (const QJsonValue device : catalog["microphones"].toArray())
            if (device["id"].toString() == mic)
                return device["name"].toString() + (device["muted"].toBool() ? " (muted)" : "");
        return mic;
    }
    return {};
}
void RecordPanel::options(QString id) {
    bool transition = animate && content && page != id;
    const bool returning = id.isEmpty();
    slide->stop();
    page = id;
    side->findChild<QLabel*>("title")->setText(page == "sound"     ? "System audio"
                                               : page == "mic"     ? "Microphone"
                                               : page == "camera"  ? "Camera overlay"
                                               : page == "options" ? "Recording options"
                                               : page == "size"    ? "Region size"
                                                                   : "Record screen");
    problem.clear();
    avoidSelection();
    if (auto* previous = viewport->takeWidget()) {
        previous->hide();
        previous->deleteLater();
    }
    replayButton.clear();
    content = new QWidget;
    content->setObjectName("recordContent");
    auto* list = new QVBoxLayout(content);
    list->setContentsMargins(0, 0, 0, 0);
    list->setSpacing(0);
    list->setSizeConstraint(QLayout::SetMinAndMaxSize);
    const auto more = [&](QString label, QString to) {
        auto* t = action(content, label, to == "size" ? "resize" : "options", [this, to] { options(to); });
        list->addWidget(t);
    };
    auto toggle = [&](QString label, bool on, std::function<void(bool)> set, QString to = {},
                      QString glyph = "pointer") {
        auto* row = new QHBoxLayout;
        auto* sw = new Switch(content, label);
        sw->setChecked(on);
        auto* text = new Tap(content, label, [to, sw, glyph](QPainter& p, const Tap& t) {
            const double y = t.height() / 2. + t.back(p);
            QString icon = to.isEmpty() ? glyph : to;
            if (!sw->isChecked() && !to.isEmpty())
                icon += "-off";
            drawIcon(p, icon, {18, y}, 21, sw->isChecked() ? blue : muted);
            const auto scope = t.accessibleDescription();
            drawText(p, {40, scope.isEmpty() ? y : y - 9}, t.text(), small, ink);
            if (!scope.isEmpty())
                drawText(p, {40, y + 10}, fitted(scope, tiny, thin, t.width() - 72), tiny, muted);
            if (!to.isEmpty())
                drawIcon(p, "right", {t.width() - 18., y}, 15, muted);
        });
        text->radius = 2;
        text->setFixedHeight(50);
        text->setAccessibleName(to.isEmpty() ? label : label + " options");
        auto describe = [this, text, sw, to] {
            const auto scope = sourceLabel(to);
            text->setAccessibleDescription(scope);
            sw->setAccessibleDescription(scope);
            const int room = side->width() - 24 - sw->width() - 72;
            text->setToolTip(textWidth(scope, tiny, thin) > room ? scope : QString());
            text->update();
        };
        describe();
        connect(text, &QAbstractButton::clicked, this, [this, sw, to] {
            if (to.isEmpty())
                sw->toggle();
            else
                options(to);
        });
        connect(sw, &QAbstractButton::toggled, content, set);
        connect(sw, &QAbstractButton::toggled, text, describe);
        row->addWidget(text, 1);
        row->addWidget(sw);
        list->addLayout(row);
        return sw;
    };
    auto combo = [&](QString label, QStringList choices, int active, std::function<void(int)> call) {
        auto* row = new QHBoxLayout;
        row->addWidget(new QLabel("  " + label));
        row->setSpacing(16);
        auto* field = new Choice;
        field->setAccessibleName(label);
        field->addItems(choices);
        field->setCurrentIndex(active);
        connect(field, &QComboBox::activated, content, call);
        row->addWidget(field, 1);
        list->addSpacing(8);
        list->addLayout(row);
        list->addSpacing(8);
    };
    if (armedReplay) {
        auto* save = command(content, "Save replay", "save", green,
                             [this] { launch({"record", "save"}); });
        save->setAccessibleDescription(saveKey);
        list->addWidget(save);
        list->addWidget(command(content, "Turn off instant replay", "stop", caution,
                                [this] { launch({"record", "replay", "off"}); }));
    } else if (page.isEmpty()) {
        replayButton = command(content, "Start instant replay", "replay", ink, [this] { record(Start::Replay); });
        const auto span = replaySeconds % 60 == 0 ? QString("%1 min").arg(replaySeconds / 60)
                                                 : QString("%1 s").arg(replaySeconds);
        const auto desc = QString("Keep the last %1").arg(span);
        replayButton->setAccessibleDescription(desc);
        if (!saveKey.isEmpty())
            replayButton->setToolTip(saveKey + " to save a replay");
        list->addWidget(replayButton);
        list->addSpacing(14);
        if (mode == "screen" && catalog["screens"].toArray().size() > 1) {
            QStringList names;
            for (const QJsonValue s : catalog["screens"].toArray())
                names << s["name"].toString();
            combo("Display", names, std::max(0, int(names.indexOf(display))), [this, names](int i) {
                display = names[i];
                refresh();
            });
        }
        toggle(
            "System audio", sound != "off",
            [this](bool on) {
                if (!on) {
                    mutedSound = sound;
                    sound = "off";
                } else if (!mutedSound.isEmpty())
                    sound = mutedSound;
                else
                    sound = apps.isEmpty() ? "system" : "apps";
            },
            "sound");
        toggle(
            "Microphone", mic != "off",
            [this](bool on) {
                if (!on && mic != "off")
                    recall("inputs", {{"mic", mic}});
                mic = on ? preferredMic() : "off";
            },
            "mic");
        auto* cameraToggle = toggle(
            "Camera", camera != "off",
            [this](bool on) {
                if (!on) {
                    lastCamera = camera;
                    camera = "off";
                } else {
                    const auto choices = catalog["cameras"].toArray();
                    camera = lastCamera.isEmpty() ? choices.first()["id"].toString() : lastCamera;
                }
                update();
            },
            "camera");
        cameraToggle->setEnabled(camera != "off" || !catalog["cameras"].toArray().isEmpty());
        more("Recording options", "options");
        list->addSpacing(10);
        if (mode == "window" && !catalog["windows"].toArray().isEmpty()) {
            auto* windows = new QListWidget;
            windows->setAccessibleName("Choose a window");
            for (const QJsonValue w : catalog["windows"].toArray()) {
                auto* item = new QListWidgetItem(
                    w["title"].toString().isEmpty() ? w["app"].toString() : w["title"].toString(),
                    windows);
                item->setData(Qt::UserRole, w.toObject());
                item->setToolTip(item->text());
                if (w["id"] == picked.value("id"))
                    windows->setCurrentItem(item);
            }
            windows->setMinimumHeight(104);
            connect(windows, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* i) {
                if (i) {
                    picked = i->data(Qt::UserRole).toJsonObject();
                    candidate = {};
                    refresh();
                }
            });
            list->addWidget(windows);
        }
    } else if (page == "camera") {
        QStringList names{"Off"}, ids{"off"};
        for (const QJsonValue device : catalog["cameras"].toArray()) {
            names << device["name"].toString();
            ids << device["id"].toString();
        }
        if (!ids.contains(camera)) {
            names << camera;
            ids << camera;
        }
        combo("Device", names, ids.indexOf(camera), [this, ids](int i) {
            if (camera != "off")
                lastCamera = camera;
            camera = ids[i];
            options("camera");
        });
        if (ids.size() == 1) {
            list->addWidget(new QLabel("  Connect a camera to add video."));
            list->addWidget(action(content, "Check again", "camera", [this] {
                devices(this, [this](QJsonObject found) {
                    catalog = found;
                    options(page);
                });
            }));
        } else if (camera != "off") {
            const bool custom = cameraBox.contains(',');
            const QStringList corners{"tl", "tr", "bl", "br"};
            const auto corner = cameraBox.section(' ', 0, 0);
            const int percent = custom ? qRound(cameraBox.section(',', 2).toDouble() * 100)
                                       : cameraBox.section(' ', 1).toInt();
            QStringList places{"Top left", "Top right", "Bottom left", "Bottom right"};
            if (custom)
                places << "Custom";
            combo("Position", places, custom ? 4 : corners.indexOf(corner),
                  [this, corners](int i) {
                      if (i < corners.size()) {
                          const int w = cameraBox.contains(',') ? qRound(cameraBox.section(',', 2).toDouble() * 100)
                                                              : cameraBox.section(' ', 1).toInt();
                          cameraBox = corners[i] + " " + QString::number(qBound(10, w, 50));
                          options("camera");
                      }
                  });
            auto* row = new QHBoxLayout;
            row->addWidget(new QLabel("  Width"));
            auto* size = new Slider(content, "Camera width");
            size->setRange(custom ? 2 : 10, custom ? 100 : 50);
            size->setValue(percent);
            auto* value = new QLabel(QString::number(percent) + "%");
            value->setMinimumWidth(46);
            row->addWidget(size, 1);
            row->addWidget(value);
            list->addLayout(row);
            connect(size, &QAbstractSlider::valueChanged, content, [this, custom, value](int width) {
                value->setText(QString::number(width) + "%");
                if (custom)
                    cameraBox = cameraBox.section(',', 0, 1) + "," + QString::number(width / 100.);
                else
                    cameraBox = cameraBox.section(' ', 0, 0) + " " + QString::number(width);
                update();
            });
            combo("Shape", {"Rounded", "Circle"}, cameraShape == "round", [this](int i) {
                cameraShape = i ? "round" : "rounded";
                update();
            });
            toggle("Mirror camera", mirror, [this](bool on) { mirror = on; }, {}, "camera");
        }
    } else if (page == "options") {
        toggle("Show pointer", keepPointer, [this](bool on) { keepPointer = on; });
        QStringList times{"Off", "3 s", "5 s", "10 s"};
        QString now = countdown == 0 ? "Off" : QString::number(countdown) + " s";
        if (!times.contains(now))
            times << now;
        combo("Countdown", times, times.indexOf(now),
              [times, this](int i) { countdown = times[i].section(' ', 0, 0).toInt(); });
        if (mode == "region")
            more("Region size", "size");
    } else if (page == "size") {
        auto* line = new QHBoxLayout;
        auto* horizontal = new QLineEdit(QString::number(selection.width()));
        auto* vertical = new QLineEdit(QString::number(selection.height()));
        horizontal->setAccessibleName("Width");
        vertical->setAccessibleName("Height");
        line->addWidget(horizontal);
        line->addWidget(new QLabel(" × "));
        line->addWidget(vertical);
        list->addSpacing(12);
        list->addLayout(line);
        const auto resize = [this, horizontal, vertical](bool byWidth) {
            int w = horizontal->text().toInt(), h = vertical->text().toInt();
            const auto area = frame.display.area;
            if (ratio > 0) {
                if (byWidth)
                    h = qRound(w / ratio);
                else
                    w = qRound(h * ratio);
            }
            if (w < 16 || h < 16 || w > area.width() || h > area.height()) {
                problem = QString("Choose a size between 16 × 16 and %1 × %2.")
                              .arg(area.width())
                              .arg(area.height());
                refresh();
                return;
            }
            horizontal->setText(QString::number(w));
            vertical->setText(QString::number(h));
            selection.setSize({w, h});
            if (selection.right() > area.right())
                selection.moveRight(area.right());
            if (selection.bottom() > area.bottom())
                selection.moveBottom(area.bottom());
            problem.clear();
            refresh();
        };
        connect(horizontal, &QLineEdit::editingFinished, this, [resize] { resize(true); });
        connect(vertical, &QLineEdit::editingFinished, this, [resize] { resize(false); });
        combo("Ratio", {"Free", "16:9", "9:16", "1:1", "4:3"},
              QList<double>{0, 16. / 9, 9. / 16, 1., 4. / 3}.indexOf(ratio), [this, resize](int index) {
                  ratio = QList<double>{0, 16. / 9, 9. / 16, 1., 4. / 3}[index];
                  resize(ratio >= 1);
              });
    } else {
        const bool isMic = page == "mic";
        auto* sources = new QListWidget;
        sources->setAccessibleName(isMic ? "Microphone" : "System audio");
        auto* all = new QListWidgetItem(isMic ? "Default microphone" : "All applications", sources);
        all->setData(Qt::UserRole, isMic ? "default" : "system");
        auto selected = isMic ? mic : sound;
        if (selected == all->data(Qt::UserRole).toString())
            sources->setCurrentItem(all);
        if (isMic) {
            for (const QJsonValue device : catalog["microphones"].toArray()) {
                auto* item = new QListWidgetItem(
                    device["name"].toString() + (device["muted"].toBool() ? " (muted)" : ""), sources);
                item->setData(Qt::UserRole, device["id"].toString());
                if (selected == device["id"].toString())
                    sources->setCurrentItem(item);
            }
        } else {
            QStringList names = apps;
            for (const QJsonValue app : catalog["apps"].toArray())
                if (!names.contains(app["name"].toString()))
                    names << app["name"].toString();
            for (const auto& name : names) {
                auto* item = new QListWidgetItem(name, sources);
                item->setCheckState(sound == "apps" && apps.contains(name) ? Qt::Checked
                                                                           : Qt::Unchecked);
            }
        }
        auto choose = [this, isMic, all, sources](QListWidgetItem* i) {
            if (isMic) {
                mic = i->data(Qt::UserRole).toString();
                options();
                return;
            }
            mutedSound.clear();
            if (i == all) {
                apps.clear();
                sound = "system";
                options();
                return;
            }
            if (sound != "apps")
                apps.clear();
            if (i->checkState() == Qt::Checked && !apps.contains(i->text()))
                apps << i->text();
            else if (i->checkState() == Qt::Unchecked)
                apps.removeAll(i->text());
            sound = apps.isEmpty() ? "off" : "apps";
            sources->clearSelection();
        };
        connect(sources, &QListWidget::itemChanged, content, choose);
        auto activate = [choose, all, isMic](QListWidgetItem* i) {
            if (isMic || i == all)
                choose(i);
        };
        if (!isMic)
            sources->setItemDelegate(new AppCheck(sources));
        connect(sources, &QListWidget::itemClicked, content, [isMic, all, activate](QListWidgetItem* item) {
            if (!isMic && item != all)
                item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
            else
                activate(item);
        });
        connect(sources, &QListWidget::itemActivated, content, activate);
        list->addWidget(sources);
        if (!isMic && sources->count() == 1) {
            sources->setFixedHeight(48);
            list->addWidget(new QLabel("  No applications playing audio"));
            list->addStretch();
        }
    }
    if (page.isEmpty() && !lastRecording().isEmpty())
        list->addWidget(
            action(content, "Last recording", "last", [this] { launch({"record", "last"}); }));
    if (!content->findChild<QListWidget*>())
        list->addStretch();
    viewport->setWidget(content);
    content->setAutoFillBackground(false);
    viewport->verticalScrollBar()->setValue(0);
    refresh();
    if (transition) {
        slide->setStartValue(returning ? -10 : 10);
        slide->start();
    }
}
void RecordPanel::record(Start how) {
    if (armedReplay) {
        launch({"record", "start"});
        return;
    }
    if (!startButton->isEnabled())
        return;
    const bool replay = how == Start::Replay;
    QStringList args = replay ? QStringList{"record", "replay", "on"}
                              : QStringList{"record", how == Start::Now ? "now" : "start"};
    args << "--mic" << mic << "--camera" << camera;
    if (!replay && mic == "off")
        args << "--mic-standby" << preferredMic();
    QString source = mode;
    if (mode == "region") {
        auto arg = QString("%1,%2 %3x%4")
                       .arg(selection.x())
                       .arg(selection.y())
                       .arg(selection.width())
                       .arg(selection.height());
        args << "--region" << arg;
        source += " " + arg;
    } else if (mode == "window") {
        const auto id = picked.value("id").toVariant().toString();
        args << "--window" << (id.isEmpty() ? "pick" : id);
        const auto app = picked.value("app").toString();
        source = app.isEmpty() ? "window pick" : "window " + app;
    } else if (!display.isEmpty()) {
        args << "--screen" << display;
        source += " " + display;
    }
    QProcess save;
    save.start(Delivery::cli(),
               {"config", "set", "record.source", source, "record.microphone", mic, "record.sound",
                sound, "record.sound_apps", apps.join(','), "record.camera", camera,
                "record.camera_box", cameraBox, "record.camera_shape", cameraShape,
                "record.camera_mirror", mirror ? "true" : "false", "record.cursor",
                keepPointer ? "true" : "false", "record.countdown", QString::number(countdown)});
    if (!save.waitForFinished(1800) || save.exitCode() != 0 ||
        save.exitStatus() != QProcess::NormalExit) {
        problem = QString::fromUtf8(save.readAllStandardError()).trimmed();
        if (problem.isEmpty())
            problem = "Could not save recording choices.";
        refresh();
        startButton->setEnabled(true);
        nowButton->setEnabled(true);
        return;
    }
    if (mic != "off")
        recall("inputs", {{"mic", mic}});
    launch(args);
}
QRect RecordPanel::canvas() const {
    if (drag)
        return dragCanvas;
    const bool placing = page == "camera" && camera != "off";
    if (collapsed || (!placing && (mode != "region" || selection.isEmpty())))
        return rect();
    const int w = side->width();
    const auto room = rect().adjusted((flipped ? w : 0) + 10, 10 + (tabs.top ? 0 : ModeTabs::height),
                                      -(flipped ? 0 : w) - 10, -10 - (tabs.top ? ModeTabs::height : 0));
    if (room.width() < 80 || room.height() < 80 || (!placing && room.contains(mapBox(selection, rect()))))
        return rect();
    QRect fit({}, size().scaled(room.size(), Qt::KeepAspectRatio));
    fit.moveCenter(room.center());
    return fit;
}
QRect RecordPanel::view(QRect area) const {
    return mapBox(area, canvas());
}
QRect RecordPanel::mapBox(QRect area, QRect canvas) const {
    const auto screen = frame.display.area;
    const auto map = [&](int x, int y) {
        return canvas.topLeft() + QPoint(qRound((x - screen.x()) * double(canvas.width()) / screen.width()),
                                         qRound((y - screen.y()) * double(canvas.height()) / screen.height()));
    };
    return {map(area.left(), area.top()), map(area.right() + 1, area.bottom() + 1) - QPoint(1, 1)};
}
QPoint RecordPanel::position(QPoint pt) const {
    const auto a = frame.display.area;
    const auto page = canvas();
    pt -= page.topLeft();
    return a.topLeft() + QPoint(qRound(pt.x() * double(a.width()) / page.width()),
                                qRound(pt.y() * double(a.height()) / page.height()));
}
Qt::Edges RecordPanel::near(QPoint point) const {
    auto box = view(selection);
    Qt::Edges near;
    if (!box.adjusted(-9, -9, 9, 9).contains(point))
        return {};
    if (qAbs(box.left() - point.x()) <= 9)
        near |= Qt::LeftEdge;
    else if (qAbs(box.right() - point.x()) <= 9)
        near |= Qt::RightEdge;
    if (qAbs(box.top() - point.y()) <= 9)
        near |= Qt::TopEdge;
    else if (qAbs(box.bottom() - point.y()) <= 9)
        near |= Qt::BottomEdge;
    return near;
}
int RecordPanel::sideX(int w) const {
    const int visible = qRound(w * progress);
    return flipped ? visible - w : width() - visible;
}
void RecordPanel::reveal(qreal amount) {
    progress = amount;
    side->move(sideX(side->width()), 0);
    update(QRect(0, tabs.top, width(), ModeTabs::height));
}
void RecordPanel::retire() {
    departing = true;
    qApp->removeEventFilter(this);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    update();
}
QRect RecordPanel::labelArea(QRect box) const {
    if (page == "camera" || box.width() <= 145 || box.height() <= 60)
        return {};
    auto visible = box.intersected(rect());
    if (side->isVisible()) {
        if (flipped)
            visible.setLeft(qMax(visible.left(), side->geometry().right() + 1));
        else
            visible.setRight(qMin(visible.right(), side->x() - 1));
    }
    visible.adjust(14, 14, -14, -8);
    if (!collapsed && !drag) {
        if (tabs.top)
            visible.setBottom(qMin(tabs.top - slimGap, visible.bottom()));
        else
            visible.setTop(qMax(ModeTabs::height + slimGap, visible.top()));
    }
    if (visible.height() < 30 || visible.width() < 56)
        return {};
    visible.setHeight(30);
    if (mode == "region")
        visible.setWidth(qMin(125, visible.width()));
    return visible;
}
void RecordPanel::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton)
        return;
    const auto pt = e->position().toPoint();
    if (!collapsed && (tabs.hit(false).contains(pt) || tabs.hit(true).contains(pt))) {
        if (tabs.hit(false).contains(pt))
            back(mode == "region" ? selection : QRect{});
        return;
    }
    if (collapsed && pt.y() < 56 && pt.x() > width() - 60) {
        collapsed = false;
        arrange();
        return;
    }
    if (armedReplay)
        return;
    if (mode == "window") {
        const auto win = windowAt(catalog["windows"].toArray(), position(pt));
        if (win.isEmpty())
            return;
        picked = win;
        candidate = {};
        options();
        return;
    }
    if (mode == "region" && labelArea(view(selection)).contains(pt)) {
        collapsed = false;
        options("size");
        return;
    }
    dragCanvas = canvas();
    if (!dragCanvas.contains(pt) && !near(pt))
        return;
    const bool fresh = mode != "region";
    fromScreen = fresh;
    if (fresh)
        change("region");
    initial = selection;
    drag = true;
    start = position(pt);
    edges = fresh ? Qt::Edges{} : near(pt);
    moving = !fresh && !edges && selection.contains(start);
    arrange();
}
bool RecordPanel::eventFilter(QObject* object, QEvent* event) {
    if (event->type() == QEvent::KeyPress && page.isEmpty() && !armedReplay &&
        (object == this || side->isAncestorOf(qobject_cast<QWidget*>(object)))) {
        auto* key = static_cast<QKeyEvent*>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
            key->modifiers().testFlag(Qt::ControlModifier)) {
            if (!key->isAutoRepeat() && !drag)
                record(Start::Now);
            return true;
        }
    }
    if (object == side && event->type() == QEvent::Enter && !candidate.isEmpty()) {
        candidate = {};
        update();
    }
    return QWidget::eventFilter(object, event);
}
void RecordPanel::mouseMoveEvent(QMouseEvent* e) {
    const auto pt = e->position().toPoint();
    const auto at = position(pt);
    const auto area = frame.display.area;
    if (!drag) {
        const bool over = !collapsed && tabs.hit(false).contains(pt);
        if (tabHover != over) {
            tabHover = over;
            update();
        }
        if (over) {
            candidate = {};
            setCursor(Qt::PointingHandCursor);
            return;
        }
        if (mode == "window") {
            candidate = windowAt(catalog["windows"].toArray(), at);
            update();
        }
        auto grip = near(pt);
        bool diagonal = grip.testFlag(Qt::TopEdge) || grip.testFlag(Qt::BottomEdge);
        bool right = grip.testFlag(Qt::LeftEdge) || grip.testFlag(Qt::RightEdge);
        setCursor(mode == "window"         ? Qt::PointingHandCursor
                  : mode != "region"       ? Qt::CrossCursor
                  : diagonal && right      ? (grip.testFlag(Qt::LeftEdge) == grip.testFlag(Qt::TopEdge)
                                                  ? Qt::SizeFDiagCursor
                                                  : Qt::SizeBDiagCursor)
                  : right                  ? Qt::SizeHorCursor
                  : diagonal               ? Qt::SizeVerCursor
                  : selection.contains(at) ? Qt::SizeAllCursor
                                           : Qt::CrossCursor);
        return;
    }
    if (moving) {
        auto pos = initial.topLeft() + at - start;
        selection.moveTo(qBound(area.left(), pos.x(), area.right() - selection.width() + 1),
                         qBound(area.top(), pos.y(), area.bottom() - selection.height() + 1));
    } else {
        int x = qBound(area.x(), at.x(), area.right() + 1),
            y = qBound(area.y(), at.y(), area.bottom() + 1);
        if (x == area.right())
            ++x;
        if (y == area.bottom())
            ++y;
        if (!edges)
            selection =
                QRect(qMin(x, start.x()), qMin(y, start.y()), qAbs(x - start.x()), qAbs(y - start.y()));
        else {
            if (!(e->modifiers() & Qt::AltModifier) && snap) {
                if (edges.testFlag(Qt::LeftEdge) || edges.testFlag(Qt::RightEdge))
                    x = snap(selection, x, true);
                if (edges.testFlag(Qt::TopEdge) || edges.testFlag(Qt::BottomEdge))
                    y = snap(selection, y, false);
            }
            if (edges & Qt::LeftEdge)
                selection.setLeft(qMin(x, selection.right() - 1));
            if (edges & Qt::RightEdge)
                selection.setRight(qMax(x - 1, selection.left() + 1));
            if (edges & Qt::TopEdge)
                selection.setTop(qMin(y, selection.bottom() - 1));
            if (edges & Qt::BottomEdge)
                selection.setBottom(qMax(y - 1, selection.top() + 1));
        }
        selection = selection.intersected(area);
        if (ratio > 0 && !selection.isEmpty()) {
            auto size = QSizeF(selection.size());
            if (size.width() / size.height() > ratio)
                size.setWidth(size.height() * ratio);
            else
                size.setHeight(size.width() / ratio);
            auto box = QRect(selection.topLeft(), size.toSize());
            if ((edges & Qt::TopEdge) || (!edges && y < start.y()))
                box.moveBottom(selection.bottom());
            if ((edges & Qt::LeftEdge) || (!edges && x < start.x()))
                box.moveRight(selection.right());
            selection = box;
        }
    }
    update();
}
void RecordPanel::mouseReleaseEvent(QMouseEvent* e) {
    if (!drag)
        return;
    mouseMoveEvent(e);
    drag = false;
    if (selection.width() < 16 || selection.height() < 16) {
        selection = initial;
        if (fromScreen)
            return change("screen");
    }
    options();
}
void RecordPanel::keyPressEvent(QKeyEvent* e) {
    if (e->isAutoRepeat() && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter ||
                             e->key() == Qt::Key_Escape || e->key() == Qt::Key_F11))
        return;
    if (e->key() == Qt::Key_Escape) {
        if (collapsed) {
            collapsed = false;
            arrange();
        } else if (!page.isEmpty())
            options();
        else if (qgetenv("SOLAR_OPEN_RECORD") == "1")
            cancel();
        else
            back(mode == "region" ? selection : QRect{});
    } else if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        if (page == "size") {
            if (auto* focus = focusWidget())
                focus->clearFocus();
            if (problem.isEmpty())
                options();
        } else if (!page.isEmpty())
            options();
        else
            record();
    } else if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right)
        change(targets[(targets.indexOf(mode) + (e->key() == Qt::Key_Left ? 2 : 1)) % 3]);
    else if (e->key() == Qt::Key_F11) {
        collapsed = !collapsed;
        arrange();
    } else if (e->matches(QKeySequence::SelectAll))
        change("screen");
    else if (e->key() == Qt::Key_R)
        change("region");
    else if (e->key() == Qt::Key_W)
        change("window");
    else if (e->key() == Qt::Key_S)
        change("screen");
}
void RecordPanel::paintEvent(QPaintEvent*) {
    if (departing)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto pageRect = canvas();
    if (pageRect != rect()) {
        p.fillRect(rect(), panel);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
    }
    p.drawImage(pageRect, frame.image);
    const auto window = picked.isEmpty() ? candidate : picked;
    const auto box = mode == "region"                        ? view(selection)
                     : mode == "window" && !window.isEmpty() ? view(areaOf(window))
                                                             : rect();
    if (mode != "screen") {
        auto dim = QRegion(pageRect).subtracted(box);
        p.setClipRegion(dim);
        auto cover = shade;
        cover.setAlpha(145);
        p.fillRect(rect(), cover);
        p.setClipping(false);
        if (mode == "window" && !picked.isEmpty() && !candidate.isEmpty() && candidate != picked)
            drawBox(p, QRectF(view(areaOf(candidate))), Qt::transparent, 0, muted, 1);
        if (!box.isEmpty()) {
            drawBox(p, QRectF(box), Qt::transparent, 0, mode == "region" ? ink : blue, 1.5);
            if (mode == "region") {
                for (int x : {box.x(), box.center().x(), box.right()})
                    for (int y : {box.y(), box.center().y(), box.bottom()})
                        if (x != box.center().x() || y != box.center().y())
                            drawBox(p, QRectF(x - 4, y - 4, 8, 8), ink, 1, Qt::black, .55);
            }
            auto text = mode == "region"
                            ? QString("%1 × %2").arg(selection.width()).arg(selection.height())
                            : window["title"].toString();
            const auto room = labelArea(box);
            if (!text.isEmpty() && !room.isEmpty()) {
                auto label = fitted(text, small, firm, room.width() - 20);
                auto at = room.topLeft();
                drawBox(p, QRectF(at, QSizeF(textWidth(label, small, firm) + 20, 30)), panel, recordingRadius);
                drawText(p, at + QPoint(10, 15), label, small, ink, firm);
            }
        }
    }
    if (drag)
        return;
    if (!collapsed && page == "camera" && camera != "off" && !box.isEmpty()) {
        const auto values = cameraBox.split(',');
        const bool custom = values.size() == 3;
        const double scale = custom ? values[2].toDouble() : cameraBox.section(' ', 1).toDouble() / 100;
        const auto stage = mode == "region" || (mode == "window" && !window.isEmpty()) ? box : pageRect;
        const auto corner = cameraBox.left(2);
        const int w = qMin(cameraShape == "round" ? stage.height() : stage.width(),
                           qRound(stage.width() * scale));
        const int h = qMin(stage.height(), cameraShape == "round" ? w : qRound(w * 9 / 16.));
        const int gap = qMin(14, qMax(0, qMin(stage.width() - w, stage.height() - h) / 2));
        const double x = custom ? values[0].toDouble() * stage.width()
                                : corner.endsWith('l') ? gap : stage.width() - w - gap;
        const double y = custom ? values[1].toDouble() * stage.height()
                                : corner.startsWith('t') ? gap : stage.height() - h - gap;
        QRectF placement(stage.x() + qBound(0., x, double(stage.width() - w)),
                         stage.y() + qBound(0., y, double(stage.height() - h)), w, h);
        auto preview = night;
        preview.setAlpha(199);
        drawBox(p, placement, preview, cameraShape == "round" ? h * .5 : 8, blue, 1.5);
        drawIcon(p, "camera", placement.center(), qMin(32., .4 * h), blue);
    }
    if (collapsed) {
        drawBox(p, {width() - 55., 8, 46, 38}, panel, recordingRadius);
        drawIcon(p, "left", {width() - 32., 27}, 19, ink);
        return;
    }
    ModeTabs::shade(p, size(), tabs.top != 0);
    tabs.paint(p, true, tabHover, progress);
}
} // namespace shutter
