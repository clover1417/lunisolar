#pragma once
#include "tokens.h"
#include <QAbstractButton>
#include <QAbstractSlider>
#include <QComboBox>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QVariantAnimation>
#include <functional>

namespace look {
QPainterPath outline(const QString& path);
void drawIcon(QPainter& p, const QString& name, QPointF middle, double size, const QColor& color,
          double width = iconLine);
QFont textFont(double size, int weight);
double textWidth(const QString& words, double size, int weight);
void drawText(QPainter& p, QPointF at, const QString& words, double size, const QColor& color,
           int weight = thin, Qt::Alignment side = Qt::AlignLeft);
QString fitted(const QString& words, double size, int weight, double room,
               Qt::TextElideMode mode = Qt::ElideRight);
void drawBox(QPainter& p, QRectF area, const QColor& fill, double radius, const QColor& edge = {},
         double width = 1);
void drawDot(QPainter& p, QPointF middle, double radius, const QColor& fill);
void drawPlate(QPainter& p, QRectF area, double radius, const QColor& fill = panel, int cast = 0,
           const QColor& edge = look::edge);
double loudness(double peak);
void drawMeter(QPainter& p, QRectF area, double peak, int cells);
void drawToggle(QPainter& p, QPointF at, double on);
void drawKey(QPainter& p, QRectF area, const QString& words);
QString timeText(qint64 ms);
QString sizeText(qint64 bytes);

class Tap : public QAbstractButton {
    Q_OBJECT
  public:
    enum Kind { Plain, Main, Soft, Danger, Link };
    using Draw = std::function<void(QPainter&, const Tap&)>;
    Tap(QWidget* parent, const QString& name, Draw draw);
    static Tap* action(QWidget* parent, const QString& name, const QString& icon, Kind kind,
                       double size = look::text);
    bool hot() const {
        return isEnabled() && underMouse();
    }
    double back(QPainter& p, const QColor& rest = Qt::transparent, const QColor& edge = {}) const;
    double radius = 4;

  protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

  private:
    Draw draw;
    QVariantAnimation feedback;
    QPointF effect;
    void transition();
};

class Ring final : public QWidget {
  public:
    explicit Ring(QWidget* window);

  protected:
    bool eventFilter(QObject* object, QEvent* event) override;
    void paintEvent(QPaintEvent*) override;

  private:
    QPointer<QWidget> target;
    QRect ring, hint;
    void follow();
};

class Choice final : public QComboBox {
  public:
    explicit Choice(QWidget* parent = nullptr);

  protected:
    void paintEvent(QPaintEvent*) override;
};

class Switch final : public Tap {
  public:
    Switch(QWidget* parent, const QString& name);

  private:
    double place = 0;
    QVariantAnimation travel;
};

class Slider final : public QAbstractSlider {
    Q_OBJECT
  public:
    Slider(QWidget* parent, const QString& name);
    void setUnity(int level);

  protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;

  private:
    static constexpr int inset = 11;
    int unity = 0;
    double position() const;
    void follow(double x);
};
} // namespace look
