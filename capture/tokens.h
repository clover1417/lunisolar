#pragma once
#include <QColor>
#include <QMargins>
#include <QSize>

namespace look {
inline const QColor bg("#101319"), panel("#1B1E23"), dock("#1B1E23"), edge("#495461"), field("#262E39"),
    fieldEdge("#485564"), line("#39434F"), ink("#F6F9FF"), muted("#BBC7D5"), quiet("#A5B2C2"),
    blue("#86D6FF"), active("#203C50"), dark("#082135"), green("#77E2BE"), recording("#FF737A"),
    amber("#F9E888"), caution("#F9E888"), off("#242C37"), hover("#2D3948"), hoverEdge("#708499"),
    pressed("#334659"), pressedEdge("#819BB1"), pressedLine("#8297AC"), mainHover("#AAE4FF"),
    mainPressed("#67BEEA"), mainLine("#4484A6"), meterOff("#48525F"), track("#596675"), rail("#536171"),
    alert("#393729"), fault("#393729"), shade(2, 7, 17), night(7, 11, 17), ring("#0C243C"),
    cast(2, 5, 8);
inline const QColor recordingPaused = amber;

inline constexpr const char* family = "Adwaita Sans";

inline constexpr int tiny = 14, small = 15, text = 16, strong = 18, title = 20;
inline constexpr int thin = 500, firm = 550, bold = 600, heavy = 650, main = 700;
inline constexpr double iconLine = 1.85;

inline constexpr QSize wideBar(390, 62), shortBar(322, 60), tower(148, 245), slimBar(300, 48),
    slimTower(86, 248);
inline constexpr int barGap = 12, slimGap = 6, castControls = 6;
inline constexpr int recordingRadius = 4;
inline constexpr int markLength = 28, markWidth = 4, markGap = 1, screenLine = 2;
inline constexpr QSize countKey(150, 42);
inline constexpr int countDial = 70, countGap = 2 * barGap;
inline constexpr QSize countBar(2 * countKey.width() + 3 * barGap,
                                countDial + countKey.height() + 2 * (barGap + countGap));
inline constexpr QSize savedCard(510, 96);
inline constexpr int cardMargin = 32, castPlate = 26;

inline constexpr int fade = 160, slide = 200, press = 80, pulse = 1600;
inline constexpr int visit = 4000, notice = 7000, cardStay = 8000,
                     undoStay = 10000;
} // namespace look
