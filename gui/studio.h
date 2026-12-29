#pragma once
#include "colors.h"
#include "document.h"
#include "words.h"
#include <QCache>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QQuickImageProvider>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <atomic>

namespace Insight { class Lens; }
class Studio : public QObject {
    Q_OBJECT
    friend class Ink;
    bool commit(const QList<Edit>& marks, const QString& kind);
    Q_PROPERTY(QStringList annotationTools READ annotationTools CONSTANT)
    Q_PROPERTY(QVariantList pigments READ pigments CONSTANT)
    Q_PROPERTY(QVariantMap theme READ theme CONSTANT)
    Q_PROPERTY(QVariantMap config READ config CONSTANT)
    Q_PROPERTY(QVariantMap viewerPreferences MEMBER viewerPreferences NOTIFY viewerPreferencesChanged)
    Q_PROPERTY(QVariantMap info READ info NOTIFY changed)
    Q_PROPERTY(QVariantList hues READ hues CONSTANT)
    Q_PROPERTY(QObject* words READ words CONSTANT)
    Q_PROPERTY(bool hasSolar READ hasSolar CONSTANT)
    Q_PROPERTY(QString qrHost READ qrHost NOTIFY qrChanged)
    Q_PROPERTY(QString raster READ raster NOTIFY updated)
    Q_PROPERTY(int revision READ revision NOTIFY updated)
    Q_PROPERTY(QVariantMap grade READ grade NOTIFY updated)
    Q_PROPERTY(QStringList filters READ filters CONSTANT)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY updated)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY updated)
    Q_PROPERTY(QStringList names READ names NOTIFY listChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY changed)
    Q_PROPERTY(QString searchError READ searchError NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY updated)
    Q_PROPERTY(bool comparing READ comparing NOTIFY changed)
    Q_PROPERTY(QString other READ other NOTIFY changed)
    Q_PROPERTY(bool smoke MEMBER test CONSTANT)
    Q_PROPERTY(QString configPath READ configPath CONSTANT)

  public:
    Studio(QVariantMap options, bool testMode);
    ~Studio();
    QImage getImage(const QString& id) const;
    QVariantMap config() const {
        return settings;
    }
    QVariantMap info() const;
    QStringList names() const;
    Q_INVOKABLE QUrl preview(int index) const;
    QString qrHost() const {
        return link.host();
    }
    bool hasSolar() const;
    Q_INVOKABLE void visitCode();
    QObject* words() const {
        return picker;
    }
    QVariantList hues() const;
    Q_INVOKABLE QVariantList shades(const QColor& color) const;
    Q_INVOKABLE QColor colorFamily(const QColor& color) const {
        return Colors::family(color);
    }
    Q_INVOKABLE QString colorName(const QColor& color) const {
        return Colors::name(color);
    }
    Q_INVOKABLE QString colorText(const QColor& color) const {
        return Colors::text(color);
    }
    Q_INVOKABLE QVariant parseColor(const QString& text) const {
        const QColor color = Colors::parse(text);
        return color.isValid() ? QVariant(color) : QVariant();
    }
    Q_INVOKABLE QVariantList recentColors() const;
    Q_INVOKABLE void keepColor(const QColor& color) {
        recent.add(color);
    }
    Q_INVOKABLE void readText(const QString& frame = {});
    Q_INVOKABLE void releaseFrame(const QString& frame) const {
        releaseSnapshot(frame);
    }
    Q_INVOKABLE void waveform(double seconds);
    Q_INVOKABLE void translate(const QString& text);
    QString raster() const {
        return QString::number(doc.base().cacheKey());
    }
    int revision() const {
        return rev;
    }
    QVariantMap grade() const {
        return doc.grade().map();
    }
    QStringList filters() const {
        return Grade::filters;
    }
    Q_INVOKABLE QVariantMap uniforms(const QVariantMap& grade) const;
    Q_INVOKABLE bool setGrade(const QVariantMap& grade);
    Q_INVOKABLE QVariantMap suggestedGrade() const;
    bool canUndo() const {
        return doc.canUndo();
    }
    bool canRedo() const {
        return doc.canRedo();
    }
    bool searching() const { return upload != nullptr; }
    QString searchError() const { return lensError; }
    Q_INVOKABLE void clearSearchError();
    Q_INVOKABLE void retrySearch();
    bool busy() const {
        return waiting;
    }
    bool dirty() const {
        return doc.dirty();
    }
    bool comparing() const {
        return !compareFile.isEmpty();
    }
    QString other() const {
        return compareFile;
    }
    QString configPath() const;
    bool has(const QString& key) const;
    Q_INVOKABLE void open(const QStringList& paths);
    Q_INVOKABLE void select(int index);
    Q_INVOKABLE void next(int direction);
    Q_INVOKABLE void compare(const QString& file);
    Q_INVOKABLE bool change(const QString& tool, const QVariantList& points = {}, qreal angle = 0);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void revert();
    Q_INVOKABLE QString sample(int x, int y);
    Q_INVOKABLE void copyText(const QString&);
    QStringList annotationTools() const;
    QVariantList pigments() const;
    QVariantMap theme() const;
    Q_INVOKABLE void copy(const QString& frame = {});
    Q_INVOKABLE bool save(const QUrl& file);
    Q_INVOKABLE QUrl exportTarget(const QString& directory, const QString& name) const;
    Q_INVOKABLE QUrl suggested(QString ext = {}) const;
    Q_INVOKABLE void request(const QString& task, const QStringList& args = {},
                             const QString& input = {});
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void paste();
    Q_INVOKABLE void reveal();
    Q_INVOKABLE void openSettings();
    Q_INVOKABLE void playbackFailed(const QString& reason);
    Q_INVOKABLE void presented();
    Q_INVOKABLE void fail(const QString&);
    Q_INVOKABLE QString local(const QUrl& url) const;
    Q_INVOKABLE void newWindow(const QStringList& args);
    Q_INVOKABLE void lens(const QString& frame = {});
    Q_INVOKABLE void editFrame(const QString& frame);
    Q_INVOKABLE QString frameFile() {
        if (!scratch.isValid()) {
            emit toast("Cannot create a temporary frame");
            return {};
        }
        return scratch.filePath("Frame-" + QString::number(++counter) + ".png");
    }
    Q_INVOKABLE QString shortcut(const QString& action) const;
  signals:
    void envelope(QVariantList levels);
    void qrChanged();
    void viewerPreferencesChanged();
    void changed();
    void listChanged();
    void updated();
    void toast(QString message);
    void completed(QString task, QString output);
    void ready();
    void error(QString message);
    void mediaChanged();

  private:
    bool loadPlayer();
    bool test = false, waiting = false, video = false, animation = false, loaded = false;
    int rev = 0, idx = 0;
    QStringList files;
    QString current, compareFile;
    QImage reference;
    Document doc;
    Words::Picker* picker;
    Colors::Recent recent;
    QCache<QString, QImage> cache;
    QVariantMap settings, viewerPreferences;
    void reloadViewer();
    QThreadPool pool;
    QTimer prefetch, inspect;
    QUrl link;
    QElapsedTimer elapsed;
    qint64 decodedAt = 0;
    std::atomic<int> requestId{0}, directoryId{0}, comparisonId{0};
    QTemporaryDir scratch;
    QProcess* job = nullptr;
    QString lensError;
    QImage searchPixels;
    void submitSearch();
    Insight::Lens* upload = nullptr;
    int counter = 0;
    void display(const QString&);
    void scan(QString dir, bool choose);
    void decode(QString path, int generation, bool preload = false, bool second = false);
    void refresh();
    void accept(QImage image, bool animated, qint64 decodeTime = 0);
    QString snapshot();
    void releaseSnapshot(const QString& path) const;
    void eventHook(QString name, QString path);
    void replaceList(QStringList list);
};
class PreviewProvider final : public QQuickAsyncImageProvider {
    std::atomic_bool closing{false};
    QThreadPool workers;

  public:
    PreviewProvider();
    ~PreviewProvider() override;
    QQuickImageResponse* requestImageResponse(const QString& id, const QSize&) override;
};
class PictureProvider final : public QQuickImageProvider {
    Studio* studio;

  public:
    explicit PictureProvider(Studio* s) : QQuickImageProvider(Image), studio(s) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override {
        QImage img;
        if (id == "icon") {
            QImageReader reader(":/lunar.svg", "svg");
            reader.setAutoDetectImageFormat(false);
            reader.setScaledSize(requested);
            img = reader.read();
        } else
            img = studio->getImage(id);
        if (size)
            *size = img.size();
        return img;
    }
};
