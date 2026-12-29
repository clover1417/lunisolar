#pragma once
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QPainterPath>
#include <QPointer>
#include <QPolygonF>
#include <QTemporaryFile>
#include <QUrl>
#include <QVariant>
#include <functional>
#include <memory>

class QProcess;

// Text in a picture: where it is, the order people read it in, and the part that is selected.
// Every position is in picture pixels.
namespace Words {
struct Word {
    QString text;
    QRectF box;
};
struct Line {
    QRectF area;
    qreal slope = 0; // rows are measured at the middle of the line
    int found = 0;
    bool ready = false;
    QList<Word> words;
    int block = -1; // lines of one paragraph share a block
    int row = 0;    // cells beside each other share a row
    int part = 0;
    bool table = false;
    qreal up = 0, down = 0;
    qreal rise(qreal x) const {
        return slope * (x - area.center().x());
    }
    QPolygonF shape(qreal left, qreal right) const;
};
struct Link {
    QUrl url;
    QString label;
    QPolygonF shape;
    bool code = false;
};
QUrl address(QString word);

class Page {
    struct Caret {
        int line = -1;
        qreal x = 0;
        auto operator<=>(const Caret&) const = default;
    };
    struct Run {
        int line, first, last;
        int begin, end;
        qreal left, right;
    };
    enum class Unit { Character, Word, Line };
    QList<Line> all;
    QHash<int, int> places;
    QList<QRectF> blocks;
    QList<Link> links;
    QPainterPath shade;
    bool ranged = false;
    Unit unit = Unit::Word;
    Caret from, until, tip;

    void arrange();
    void connect();
    void paint();
    void addLinks(const Line& line);
    std::pair<Caret, Caret> range() const;
    std::pair<Caret, Caret> grown(const Caret& at) const;
    QList<Run> runs() const;
    int nearest(QPointF at) const;
    QString between(const Run& before, const Run& after) const;
    qreal advance(const Line& line) const;

  public:
    void lay(QList<Line> found);
    void fill(int found, QList<Word> words);
    bool load(const QJsonObject& document);
    void settle();
    void addCode(const Link& link) {
        if (!link.label.isEmpty() && link.shape.size() >= 3 && !link.shape.boundingRect().isEmpty())
            links.append(link);
    }
    void reset() {
        *this = Page();
    }
    const QList<Line>& lines() const {
        return all;
    }
    const QPainterPath& cover() const {
        return shade;
    }
    int hit(QPointF at, qreal reach = 0) const;
    const Link* linkAt(QPointF at, qreal reach = 0) const;
    const QList<Link>& targets() const {
        return links;
    }

    void press(QPointF at, int clicks, bool extend, qreal reach = 0);
    void drag(QPointF at);
    void step(int words, int lines);
    void selectAll();
    void clear() {
        ranged = false;
        from = until = tip = {};
    }
    bool selected() const;
    bool waiting() const;
    QList<QPolygonF> marks() const;
    QPainterPath highlight() const;
    QRectF bounds() const;
    QRectF wish() const;
    QString text() const;
};

class Picker : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool reading READ reading NOTIFY pageChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY pageChanged)
    Q_PROPERTY(bool failed READ failed NOTIFY pageChanged)
    Q_PROPERTY(bool empty READ empty NOTIFY pageChanged)
    Q_PROPERTY(bool positioned READ positioned NOTIFY pageChanged)
    Q_PROPERTY(QVariantList links READ links NOTIFY pageChanged)
    Q_PROPERTY(bool selected READ selected NOTIFY selectionChanged)
    Page sheet;
    QString program, source, fallback;
    QPointer<QProcess> job;
    std::shared_ptr<QTemporaryFile> file;
    QByteArray partial, plain, wished;
    struct InkRun {
        QPoint position;
        QImage ink;
    };
    QImage pixels;
    QList<InkRun> glyphs;
    void extractInk();
    int turn = 0;
    bool busy = false, broken = false, settled = false;

    void halt();
    void launch(bool live = true);
    void receive();
    void finish(bool good);
    void ask(const QRectF& area);
    QString payload() const;

  public:
    explicit Picker(QString program, QObject* parent = nullptr);
    ~Picker() override;
    void read(const QString& key, std::function<QImage()> picture);
    Q_INVOKABLE void forget();
    const Page& page() const {
        return sheet;
    }
    bool reading() const {
        return busy;
    }
    bool failed() const {
        return broken;
    }
    bool empty() const {
        return settled && !broken && fallback.isEmpty() && !positioned();
    }
    bool ready() const {
        return settled && !broken && !empty();
    }
    bool positioned() const {
        return !sheet.cover().isEmpty();
    }
    bool selected() const {
        return sheet.selected();
    }
    QVariantList links() const;
    void paint(QPainter& painter, QPointF hover, qreal reach) const;

    Q_INVOKABLE void press(QPointF at, int clicks, bool extend, qreal reach);
    Q_INVOKABLE void drag(QPointF at);
    Q_INVOKABLE void release();
    Q_INVOKABLE void step(int words, int lines);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clear();
    Q_INVOKABLE int targetAt(QPointF at, qreal reach) const;
    Q_INVOKABLE bool follow(QPointF at, qreal reach);
    Q_INVOKABLE bool activate(int index);
    Q_INVOKABLE void copy();
    Q_INVOKABLE void translate();
    Q_INVOKABLE void search();
    Q_INVOKABLE QString text() const {
        return sheet.text();
    }

  signals:
    void laid();
    void pageChanged();
    void selectionChanged();
    void copied(QString text);
    void translated(QString text);
    void opened(QUrl url);
    void unplaced(QString text);
};
} // namespace Words
