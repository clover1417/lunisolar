#pragma once
#include "document.h"
#include "implements.h"
#include <QByteArray>
#include <QElapsedTimer>
#include <optional>

// Everything a pointer and a keyboard can do to the marks of a Document. Lunar's editor and Solar's
// overlay both drive this class, so a mark behaves the same in either.
//
// Points are in picture units. `zoom` is the number of screen pixels per unit.
class Board {
  public:
    struct Look {
        QString tool;
        int count = 0;
        QColor ink;
        qreal size = 0; // Screen pixels.
        int minimum = 1, maximum = 24;
        bool filled = false, sharp = false;
        QString dash = "solid", heads = "none";
        QColor fill;
        int rounding = 20, strength = 35;
        bool whole = false;
        bool inked = false, sized = false, fillable = false, cornered = false, strong = false;
    };
    static constexpr const char* mime = "application/x-lunar-marks";

    explicit Board(Document& document) : doc(document) {}
    std::function<bool(const QList<Edit>&, const QString&)> submit;
    std::function<void()> chosen;
    std::function<void()> written;
    std::function<void(const QString&)> notice;

    void look(qreal zoom, const QRectF& view);
    const QString& tool() const {
        return current;
    }
    void use(const QString& tool);

    void press(QPointF at, Qt::KeyboardModifiers keys, bool twice);
    void drag(QPointF at, Qt::KeyboardModifiers keys);
    void release(QPointF at, Qt::KeyboardModifiers keys);
    void cancel();
    bool hover(QPointF at);
    void leave();
    bool key(int key, Qt::KeyboardModifiers keys);
    bool busy() const {
        return act != Act::None;
    }
    bool holds(QPointF at) const {
        return grab(at).has_value();
    }
    bool takes(QPointF at) const;
    Qt::CursorShape cursor(QPointF at, bool pressed) const;

    int count() const {
        return int(picks.size());
    }
    bool fresh() const {
        return drawn && count() == 1;
    }
    Look style() const;
    Implements::Brush brush(const QString& tool) const {
        return brushes.get(tool);
    }
    QString latest(const QString& group) const {
        return brushes.latest(group);
    }
    void setInk(const QColor& ink);
    void setSize(int pixels);
    void setFilled(bool filled);
    void setSharp(bool sharp);
    void setVariant(const QString& tool);
    void setDash(const QString& style);
    void setHeads(const QString& heads);
    void setStrength(int percent);
    void setWhole(bool whole);
    void clear();
    void setFill(const QColor& fill);
    void setRounding(int percent);
    void settle();
    void selectAll();
    void deselect();
    void remove();
    void duplicate();
    void raise(int steps);
    QByteArray pack() const;
    bool unpack(const QByteArray& data, std::optional<QPointF> centre);

    const Edit* entry() const {
        return writing ? &*writing : nullptr;
    }
    void type(const QString& text);
    void finish(bool keep);

    void sync();
    void paint(QPainter& painter, const QRectF& picture, const QRectF& seen, bool editing) const;
    void sample(QPainter& painter, const QRectF& area) const;

  private:
    enum class Act { None, Draw, Erase, Area, Move, Resize, Rotate, Bend };
    enum Grip { NorthWest, North, NorthEast, East, SouthEast, South, SouthWest, West, Turn, First, Middle, Last };
    struct Frame {
        QRectF box;
        qreal angle = 0, pad = 0;
        QTransform turn() const;
    };
    struct Point {
        Grip grip;
        QPointF at;
    };

    Document& doc;
    mutable Implements::Brushes brushes;
    QString current = "select", brushTool = "pen";
    qreal zoom = 1;
    QRectF view;
    Act act = Act::None;
    Grip grip = SouthEast;
    QPointF start, last, offset;
    QPolygonF samples;
    QList<Edit> before, live;
    QList<int> picks, kept, clones;
    QSet<int> doomed;
    Edit draft;
    Frame held;
    int hovered = 0;
    bool moved = false, drawn = false, toggled = false;
    bool locked = false;
    std::optional<Edit> writing;
    QElapsedTimer nudged;

    const QList<Edit>& marks() const {
        return act == Act::None ? doc.marks() : live;
    }
    const Edit* find(int id) const;
    const Edit* only() const;
    int hit(QPointF at) const;
    std::optional<Frame> frame() const;
    QList<Point> grips() const;
    std::optional<Point> grab(QPointF at) const;
    bool commit(const QList<Edit>& marks, const QString& kind = {});
    void pick(QList<int> ids, bool fresh = false);
    void change(const QString& kind, const std::function<void(Edit&)>& edit);
    void write(Edit mark);
    void draw(QPointF at, Qt::KeyboardModifiers keys);
    void sweep(QPointF at, bool whole);
    void shift(QPointF at, Qt::KeyboardModifiers keys);
    void resize(QPointF at, Qt::KeyboardModifiers keys);
    void rotate(QPointF at, Qt::KeyboardModifiers keys);
    void bend(QPointF at, Qt::KeyboardModifiers keys);
};
