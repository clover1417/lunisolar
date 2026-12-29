#pragma once
#include "grade.h"
#include <QColor>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPainterPath>
#include <QPolygonF>
#include <QSet>
#include <QString>
#include <QTransform>
#include <functional>
class QFont;
class QPainter;

struct Edit {
    QString tool;
    // Brushes: centre line. Line and arrow: both ends, with an optional bend between them.
    // Everything else: two opposite corners before rotation.
    QPolygonF points;
    QColor color;
    qreal width = 1; // Stroke width or height of the letters.
    QString label;
    qreal angle = 0; // Degrees clockwise about the centre of the box. A crop levels the picture by it.
    bool filled = false;
    bool sharp = false;
    bool wrapped = false;
    int id = 0;
    QString dash = "solid", heads = tool == "arrow" ? "end" : "none";
    QColor fill = {};
    int rounding = 20;
    QPainterPath cuts = {};
    int strength = 35; // Of a blur or pixelation, in percent.
    qreal unit = 1;    // Picture units per screen pixel when it was painted.
    bool shape() const {
        return tool == "rect" || tool == "ellipse" || tool == "triangle" || tool == "diamond";
    }
    QTransform localFrame() const;
    QPainterPath painted() const;
    QPainterPath arrows() const;
    QPen pen() const;

    bool operator==(const Edit& other) const;
    bool freehand() const {
        return tool == "pen" || tool == "highlight" || covering();
    }
    bool linear() const {
        return tool == "line" || tool == "arrow";
    }
    bool filter() const {
        return tool == "blur" || tool == "pixelate";
    }
    bool covering() const {
        return tool == "redact" || filter();
    }
    bool solid() const {
        return filled || tool == "text";
    }
    int cell() const;
    bool valid() const;
    QRectF box() const;
    QRectF bounds() const;
    QTransform spin() const;
    QPainterPath path() const;
    QPointF middle() const;
    qreal distance(QPointF point) const;
    void transform(const QTransform& map, bool weight);
    void fit();
    void draw(QPainter& painter) const;
    static constexpr int typeSize = 100;
    static QFont face(int pixels = typeSize);
    static qreal cover(QSizeF size, qreal degrees);

  private:
    QPainterPath spine() const;
};

class Document {
  public:
    using Ground = std::function<QImage(const QRect&)>;
    void reset(QImage picture);
    void reset(Ground source, const QRect& extent);
    const QImage& base() const {
        return rendered;
    }
    const QImage& developed() const;
    const QImage& image() const;
    const QRect& area() const {
        return extent;
    }
    const QList<Edit>& marks() const {
        return steps[cursor].marks;
    }
    QRect frame() const {
        return steps[cursor].frame;
    }
    bool setFrame(QRect area);
    const Grade& grade() const {
        return steps[cursor].grade;
    }
    bool setGrade(const Grade& grade, const QString& kind = {});
    bool apply(Edit edit);
    bool commit(QList<Edit> marks, const QString& kind = {});
    void seal() {
        steps[cursor].kind.clear();
    }
    int mint() {
        return ++serial;
    }
    bool undo();
    bool redo();
    void markExported() {
        exported = cursor;
        seal();
    }
    bool dirty() const {
        return cursor != 0 && cursor != exported;
    }
    bool canUndo() const {
        return cursor > 0;
    }
    bool canRedo() const {
        return cursor + 1 < steps.size();
    }
    void draw(QPainter& painter, const QList<Edit>& marks, int hidden = 0,
              const QSet<int>& faded = {}) const;

  private:
    struct Step {
        QList<Edit> marks;
        qsizetype changes = 0;
        QString kind;
        QRect frame{};
        Grade grade{};
    };
    struct Patch {
        QImage image;
        QRectF area;
    };
    QImage original, rendered;
    Ground ground;
    QRect extent;
    QList<Edit> changes;
    QList<Step> steps{Step{}};
    qsizetype cursor = 0, exported = 0;
    int serial = 0;
    mutable QImage composite, toned;
    mutable QHash<size_t, Patch> patches;
    void push(Step step);
    bool extends(const QString& kind) const;
    void move(qsizetype to);
    void paint(QPainter& painter, const QList<Edit>& marks, qsizetype count, int hidden,
               const QSet<int>& faded, QHash<size_t, Patch>& used) const;
    void cover(QPainter& painter, const QList<Edit>& marks, qsizetype index, int hidden,
               QHash<size_t, Patch>& used) const;
};
