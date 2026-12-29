#pragma once
#include "board.h"
#include "studio.h"
#include <QPointer>
#include <QQuickPaintedItem>
#include <memory>

class Ink : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QPointF origin MEMBER offset NOTIFY moved)
    Q_PROPERTY(qreal ratio MEMBER zoom NOTIFY moved)
    Q_PROPERTY(QRectF port MEMBER port NOTIFY moved)
    Q_PROPERTY(bool editing MEMBER editing NOTIFY moved)
    Q_PROPERTY(qreal tilt MEMBER tilt NOTIFY moved)
    Q_PROPERTY(qreal growth READ growth NOTIFY moved)
    Q_PROPERTY(QString tool READ tool WRITE use NOTIFY toolChanged)
    Q_PROPERTY(QVariantMap look READ look NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(int total READ total NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY pressed)
    Q_PROPERTY(int cursor MEMBER shape NOTIFY pointed)
    Q_PROPERTY(QVariantMap entry READ entry NOTIFY written)
    // Device pixels per point. The screen reports a rounded value on Wayland.
    Q_PROPERTY(qreal density READ density NOTIFY densityChanged)
    Studio* owner = nullptr;
    std::unique_ptr<Board> board;
    QPointF offset;
    QRectF port;
    qreal zoom = 1, tilt = 0;
    bool editing = false;
    int shape = Qt::ArrowCursor;
    QString lastTool = "pen";
    QPointF map(QPointF at) const {
        return (at - offset) / zoom;
    }
    void point(QPointF at, bool down);
    void itemChange(ItemChange change, const ItemChangeData& data) override;

  public:
    Ink();
    QString tool() const {
        return board ? board->tool() : lastTool;
    }
    void use(const QString& tool);
    QVariantMap look() const;
    qreal growth() const;
    const Board* brushes() const {
        return board.get();
    }
    int count() const {
        return board ? board->count() : 0;
    }
    int total() const;
    qreal density() const;
    bool busy() const {
        return board && board->busy();
    }
    QVariantMap entry() const;
    Q_INVOKABLE void bind(Studio* studio);
    Q_INVOKABLE QString latest(const QString& group) const;
    Q_INVOKABLE void press(QPointF at, int keys, bool twice);
    Q_INVOKABLE void drag(QPointF at, int keys);
    Q_INVOKABLE void release(QPointF at, int keys);
    Q_INVOKABLE void hover(QPointF at);
    Q_INVOKABLE void leave();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE bool key(int key, int keys);
    Q_INVOKABLE void type(const QString& text);
    Q_INVOKABLE void finish(bool keep = true);
    Q_INVOKABLE void deselect();
    Q_INVOKABLE void remove();
    Q_INVOKABLE void duplicate();
    Q_INVOKABLE void toFront();
    Q_INVOKABLE void toBack();
    Q_INVOKABLE void setInk(const QColor& ink);
    Q_INVOKABLE void setSize(int pixels);
    Q_INVOKABLE void setFilled(bool filled);
    Q_INVOKABLE void setSharp(bool sharp);
    Q_INVOKABLE void setVariant(const QString& tool);
    Q_INVOKABLE void setDash(const QString& style);
    Q_INVOKABLE void setHeads(const QString& heads);
    Q_INVOKABLE void setStrength(int percent);
    Q_INVOKABLE void setWhole(bool whole);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void setFill(const QColor& fill);
    Q_INVOKABLE void setRounding(int percent);
    Q_INVOKABLE void settle();
    Q_INVOKABLE QColor pigment(const QString& tool) const;
    Q_INVOKABLE bool copy();
    Q_INVOKABLE bool paste(QPointF at);
    void paint(QPainter*) override;
  signals:
    void moved();
    void changed();
    void toolChanged();
    void pressed();
    void pointed();
    void written();
    void densityChanged();
};

class TextOverlay : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QPointF origin MEMBER origin NOTIFY changed)
    Q_PROPERTY(QPointF hover MEMBER hover NOTIFY changed)
    Q_PROPERTY(qreal ratio MEMBER ratio NOTIFY changed)

    QPointer<Words::Picker> words;
    QPointF origin, hover;
    qreal ratio = 1;

  public:
    TextOverlay();
    Q_INVOKABLE void bind(QObject* source);
    void paint(QPainter*) override;

  signals:
    void changed();
};

class Sample : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(Ink* ink READ following WRITE follow NOTIFY followed)
    QPointer<Ink> ink;

  public:
    Sample();
    Ink* following() const {
        return ink;
    }
    void follow(Ink* next);
    void paint(QPainter*) override;
  signals:
    void followed();
};
