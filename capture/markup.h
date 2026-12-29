#pragma once
#include "../gui/board.h"
#include "../gui/colors.h"
#include <QScrollArea>

class QVBoxLayout;
class QLineEdit;
class QHBoxLayout;
class QPushButton;

namespace shutter {
class Markup final : public QScrollArea {
  public:
    Markup(QWidget* parent, Board& board, bool animate = false);
    std::function<void()> sample;
    void sync();
    void place(QRect available);
    void editHex();
    void picked(QColor color);

  private:
    using Look = Board::Look;
    Board& board;
    const bool animate;
    Colors::Recent recent;
    QVBoxLayout* column = nullptr;
    QList<std::function<void(const Look&)>> bindings;
    QString mode;
    QRect room;
    bool filling = false;
    QLineEdit* hex = nullptr;
    QColor pigment(const Look& look) const;
    void color(QColor value, bool finish);
    void rebuild(const Look& look);
    QHBoxLayout* row();
    void colors();
    void thickness(const Look& look);
    void options(const QStringList& ids, const QStringList& names, const QStringList& glyphs,
                 std::function<QString(const Look&)> active,
                 const std::function<void(const QString&)>& change);
    void slider(const QString& label, const QString& suffix, int low, int high,
                std::function<int(const Look&)> get, std::function<void(int)> set);
};
} // namespace shutter
