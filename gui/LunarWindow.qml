import QtQuick

FocusScope {
    focus: true
    readonly property Item contentItem: host.contentItem
    readonly property font font: host.font
    readonly property var activeFocusItem: host.activeFocusItem
    readonly property var activeFocusControl: host.activeFocusControl
    readonly property color color: host.color
    readonly property var prefs: studio.viewerPreferences
    readonly property bool motion: prefs.animation !== false && !studio.smoke
    readonly property int revealTime: motion ? 165 : 0
    readonly property int dismissTime: motion ? 140 : 0
    readonly property int responseTime: motion ? 105 : 0
    readonly property int pressTime: motion ? 65 : 0

    readonly property int labelSize: font.pixelSize + 1
    readonly property int captionSize: font.pixelSize - 1
    readonly property int lift: Math.round(font.pixelSize / 2)
    readonly property int toolTarget: 3 * font.pixelSize
    readonly property int smallTarget: toolTarget - 4
    readonly property int optionTarget: toolTarget + 2
    readonly property int glyphSize: Math.round(optionTarget / 2)
    readonly property int controlGap: Math.round(toolTarget / 7)
    readonly property int topInset: compact ? 8 : 10
    readonly property bool compact: width < 640
    readonly property real shadeReach: Math.min(toolTarget * 2, height * .14)

    readonly property var theme: host.theme
    readonly property color canvasColor: theme.canvas
    readonly property color panelColor: theme.panel
    readonly property color headerColor: theme.header
    readonly property color raised: theme.raised
    readonly property color edge: theme.edge
    readonly property color soft: theme.soft
    readonly property color bright: theme.bright
    readonly property color accentColor: theme.accent
    readonly property color moonlight: theme.moonlight
    readonly property color destructiveColor: theme.destructive
    readonly property color muted: Qt.tint(edge, translucent(soft, .48))
    readonly property color controlHover: translucent(bright, .10)
    readonly property color controlPress: translucent(accentColor, .20)
    readonly property color modalShade: canvasShade(.54)

    function translucent(ink: color, alpha: real): color {
        return Qt.rgba(ink.r, ink.g, ink.b, alpha);
    }
    function canvasShade(alpha: real): color {
        return translucent(palette.shadow, alpha);
    }
}
