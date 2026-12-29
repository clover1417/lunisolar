import QtQuick
import QtQuick.Shapes
import "Glyphs.js" as Glyphs

Item {
    id: root
    property string glyph
    property color ink: win.bright
    property real weight: 1.95
    readonly property bool filled: ["pause", "play", "back", "skip", "select"].indexOf(glyph) >= 0
    implicitWidth: 20
    implicitHeight: 20
    Rectangle {
        visible: root.glyph === "highlight"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        width: parent.width * .9
        height: Math.max(2, parent.height / 8)
        radius: height / 2
        color: visible ? win.brush.markerInk || win.accentColor : "transparent"
    }
    Shape {
        Component.onCompleted: if ("preferredRendererType" in this)
            this.preferredRendererType = Shape.CurveRenderer
        width: 24
        height: 24
        transformOrigin: Item.TopLeft
        scale: root.width / 24
        ShapePath {
            strokeWidth: root.filled ? -1 : root.glyph === "more" ? 4 : root.weight
            strokeColor: root.ink
            fillColor: root.filled ? root.ink : "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg {
                path: Glyphs.paths[root.glyph] || ""
            }
        }
    }
}
