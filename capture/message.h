#pragma once
#include "surface.h"
#include "kit.h"

namespace shutter {

class Message final : public Surface {
  public:
    struct Action {
        QString name, glyph;
        look::Tap::Kind kind;
        std::function<void()> run;
    };
    Message(const QString& glyph, const QString& title, const QString& text, const QList<Action>& actions);
    std::function<void()> closed;
    static void say(const QString& glyph, const QString& title, const QString& text,
                    const QList<Action>& actions, std::function<void()> closed);

  protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent*) override;

  private:
    QString glyph, title, text;
    QRect card, body;
};
void placeCard(Surface& surface, QSize card, int margin);
} // namespace shutter
