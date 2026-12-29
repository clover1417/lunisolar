#pragma once
#include <QPointer>
#include <QScreen>
#include <QWidget>
#include <functional>

namespace shutter {

class Surface : public QWidget {
  public:
    enum Input { Nothing, Pointer, Keys };
    Surface(const QString& scope, Input input);
    static void choosePlatform();
    static bool attachLayer(QWindow* window, const QString& scope, bool keys, bool fullscreen);
    static bool placeable();
    static bool translucent();
    void place(QScreen* screen, const QRect& area);
    // Clears the picture before the window goes, so no fading copy of it can be recorded.
    void vanish(std::function<void()> then = {});
    void accept(const QRegion& part);
    bool cleared() const {
        return clear;
    }

  protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  private:
    Input input;
    bool clear = false;
    QRegion clicks;
    QList<QPointer<QWidget>> covered;
};
} // namespace shutter
