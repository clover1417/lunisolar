#pragma once
#include "kit.h"
#include "session.h"
#include <QTimer>
#include <QWidget>

namespace shutter {

class Transport final : public QWidget {
    Q_OBJECT
  public:
    enum Form { Wide, Short, Tower, SlimBar, SlimTower };
    Transport(QWidget* parent, Session& session);
    static QSize sizeOf(Form form);
    void shape(Form form);
    Form form() const {
        return now;
    }
    void tell(const QString& glyph, const QString& text, bool lasting = false);
    void refresh();
    void askDiscard() {
        act("trash");
    }

  signals:
    void stop();
    void resume();
    void screenshot();
    void discard();

  protected:
    void paintEvent(QPaintEvent*) override;

  private:
    Session& session;
    Form now = Wide;
    QList<look::Tap*> parts;
    QTimer quiet;
    QString message, toldCode;
    bool more = false, confirm = false;
    void act(QString id);
    void build();
    QString label(const QString& id) const;
    QString glyph(const QString& id) const;
    QStringList offered() const;
    QStringList shown;
};
} // namespace shutter
