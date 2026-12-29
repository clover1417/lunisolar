#include "ink.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QPainter>
#include <QQuickWindow>
#include <climits>

TextOverlay::TextOverlay() {
    connect(this, &TextOverlay::changed, this, [this] { update(); });
}

void TextOverlay::bind(QObject* source) {
    words = qobject_cast<Words::Picker*>(source);
    if (words) {
        connect(words, &Words::Picker::pageChanged, this, &TextOverlay::changed);
        connect(words, &Words::Picker::selectionChanged, this, &TextOverlay::changed);
    }
}

void TextOverlay::paint(QPainter* p) {
    if (!words || ratio <= 0)
        return;
    p->translate(origin);
    p->scale(ratio, ratio);
    words->paint(*p, hover, 5 / ratio);
}

Sample::Sample() {
    setAntialiasing(true);
}
void Sample::follow(Ink* next) {
    if (ink == next)
        return;
    if (ink)
        disconnect(ink, nullptr, this, nullptr);
    ink = next;
    if (ink)
        connect(ink, &Ink::changed, this, [this] { update(); });
    emit followed();
    update();
}
void Sample::paint(QPainter* p) {
    if (ink && ink->brushes())
        ink->brushes()->sample(*p, {0, 0, width(), height()});
}

Ink::Ink() {
    setAntialiasing(true);
    connect(this, &Ink::moved, this, [this] {
        if (board && zoom > 0)
            board->look(zoom, {map({}), QSizeF(width(), height()) / zoom});
        update();
    });
    connect(this, &QQuickItem::widthChanged, this, &Ink::moved);
    connect(this, &QQuickItem::heightChanged, this, &Ink::moved);
    connect(this, &Ink::changed, this, [this] { update(); });
    connect(this, &Ink::written, this, [this] { update(); });
}
void Ink::bind(Studio* studio) {
    owner = studio;
    board = std::make_unique<Board>(studio->doc);
    board->use(lastTool);
    board->submit = [this](const QList<Edit>& marks, const QString& kind) {
        return owner->commit(marks, kind);
    };
    board->chosen = [this] {
        if (std::exchange(lastTool, board->tool()) != board->tool())
            emit toolChanged();
        emit changed();
    };
    board->written = [this] { emit written(); };
    board->notice = [this](const QString& text) { emit owner->toast(text); };
    connect(studio, &Studio::updated, this, [this] {
        board->sync();
        emit changed();
    });
    connect(studio, &Studio::mediaChanged, this, [this] { board->finish(false); });
    connect(studio, &QObject::destroyed, this, [this] {
        board.reset();
        owner = nullptr;
    });
    emit moved();
    emit changed();
}
void Ink::use(const QString& tool) {
    if (board)
        board->use(tool);
    else
        lastTool = tool;
}
QVariantMap Ink::look() const {
    if (!board)
        return {};
    const auto look = board->style();
    return {{"markerInk", board->brush("highlight").ink},
            {"tool", look.tool},         {"count", look.count},     {"ink", look.ink},
            {"size", look.size},         {"minimum", look.minimum}, {"maximum", look.maximum},
            {"inked", look.inked},       {"sized", look.sized},     {"fillable", look.fillable},
            {"strength", look.strength}, {"strong", look.strong},   {"whole", look.whole},
            {"dash", look.dash},       {"heads", look.heads},
            {"fill", look.fill},         {"rounding", look.rounding},
            {"filled", look.filled},     {"sharp", look.sharp},     {"cornered", look.cornered}};
}
qreal Ink::density() const {
    return window() ? window()->effectiveDevicePixelRatio() : 1;
}
void Ink::itemChange(ItemChange change, const ItemChangeData& data) {
    QQuickPaintedItem::itemChange(change, data);
    if (change == ItemDevicePixelRatioHasChanged || change == ItemSceneChange)
        emit densityChanged();
}
QString Ink::latest(const QString& group) const {
    return board ? board->latest(group) : group;
}
int Ink::total() const {
    return owner ? int(owner->doc.marks().size()) : 0;
}
qreal Ink::growth() const {
    return owner ? Edit::cover(owner->doc.area().size(), tilt) : 1;
}
QVariantMap Ink::entry() const {
    const auto* text = board ? board->entry() : nullptr;
    if (!text)
        return {};
    const auto corner = text->spin().map(text->box().topLeft()) * zoom + offset;
    return {{"id", text->id},
            {"x", corner.x()},
            {"y", corner.y()},
            {"angle", text->angle},
            {"scale", text->width * zoom / Edit::typeSize},
            {"wrap", text->wrapped ? text->box().width() / text->width * Edit::typeSize : 0},
            {"ink", text->color},
            {"text", text->label}};
}
void Ink::point(QPointF at, bool down) {
    const int next = board->cursor(map(at), down);
    if (std::exchange(shape, next) != next)
        emit pointed();
}
void Ink::press(QPointF at, int keys, bool twice) {
    if (!board || !owner->has("annotation"))
        return;
    board->press(map(at), Qt::KeyboardModifiers(keys), twice);
    point(at, true);
    emit pressed();
    update();
}
void Ink::drag(QPointF at, int keys) {
    if (!busy())
        return;
    board->drag(map(at), Qt::KeyboardModifiers(keys));
    update();
}
void Ink::release(QPointF at, int keys) {
    if (!busy())
        return;
    board->release(map(at), Qt::KeyboardModifiers(keys));
    point(at, false);
    emit pressed();
    update();
}
void Ink::hover(QPointF at) {
    if (!board || busy())
        return;
    if (board->hover(map(at)))
        update();
    point(at, false);
}
void Ink::leave() {
    if (!board)
        return;
    board->leave();
    update();
}
void Ink::cancel() {
    if (!busy())
        return;
    board->cancel();
    emit pressed();
    update();
}
bool Ink::key(int key, int keys) {
    return board && board->key(key, Qt::KeyboardModifiers(keys));
}
void Ink::type(const QString& text) {
    if (board)
        board->type(text);
}
void Ink::finish(bool keep) {
    if (board)
        board->finish(keep);
}
void Ink::deselect() {
    if (board)
        board->deselect();
}
void Ink::remove() {
    if (board)
        board->remove();
}
void Ink::duplicate() {
    if (board)
        board->duplicate();
}
void Ink::toFront() {
    if (board)
        board->raise(INT_MAX);
}
void Ink::toBack() {
    if (board)
        board->raise(INT_MIN);
}
void Ink::setInk(const QColor& ink) {
    if (board)
        board->setInk(ink);
}
void Ink::setSize(int pixels) {
    if (board)
        board->setSize(pixels);
}
void Ink::setFilled(bool filled) {
    if (board)
        board->setFilled(filled);
}
void Ink::setSharp(bool sharp) {
    if (board)
        board->setSharp(sharp);
}
void Ink::setVariant(const QString& tool) {
    if (board)
        board->setVariant(tool);
}
void Ink::setDash(const QString& style) {
    if (board)
        board->setDash(style);
}
void Ink::setHeads(const QString& heads) {
    if (board)
        board->setHeads(heads);
}
void Ink::setStrength(int percent) {
    if (board)
        board->setStrength(percent);
}
void Ink::setWhole(bool whole) {
    if (board)
        board->setWhole(whole);
}
void Ink::clear() {
    if (board)
        board->clear();
}
void Ink::setFill(const QColor& fill) {
    if (board)
        board->setFill(fill);
}
void Ink::setRounding(int percent) {
    if (board)
        board->setRounding(percent);
}
void Ink::settle() {
    if (board)
        board->settle();
}
QColor Ink::pigment(const QString& tool) const {
    return board ? board->brush(tool).ink : QColor();
}
bool Ink::copy() {
    if (!board || !board->count())
        return false;
    auto* data = new QMimeData;
    data->setImageData(owner->doc.image());
    data->setData(Board::mime, board->pack());
    QGuiApplication::clipboard()->setMimeData(data);
    return true;
}
bool Ink::paste(QPointF at) {
    if (!board || !owner->has("annotation"))
        return false;
    const auto* data = QGuiApplication::clipboard()->mimeData();
    if (!data || !data->hasFormat(Board::mime))
        return false;
    const auto spot = map(at);
    const bool over = QRectF(owner->doc.area()).contains(spot);
    return board->unpack(data->data(Board::mime), over ? std::optional(spot) : std::nullopt);
}
void Ink::paint(QPainter* p) {
    if (!board || zoom <= 0)
        return;
    p->setRenderHint(QPainter::Antialiasing);
    p->translate(offset);
    p->scale(zoom, zoom);
    if (!qFuzzyIsNull(tilt)) {
        const QRectF area = owner->doc.area();
        p->setClipRect(area);
        p->translate(area.center());
        p->rotate(tilt);
        p->scale(growth(), growth());
        p->translate(-area.center());
        board->paint(*p, area, area, false);
        return;
    }
    board->paint(*p, owner->doc.area(), {map(port.topLeft()), port.size() / zoom}, editing);
}
