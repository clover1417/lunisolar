import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import Lunar.Ink 1.0

Column {
    id: root
    property real value: 1
    property int from: 1
    property int to: 24
    signal moved(int size)
    signal settled

    component Wedge: Shape {
        id: wedge
        property color fill
        Component.onCompleted: if ("preferredRendererType" in this)
            this.preferredRendererType = Shape.CurveRenderer
        ShapePath {
            strokeWidth: -1
            fillColor: wedge.fill
            startX: 0
            startY: wedge.height / 2 - 1
            PathLine { x: slider.width - wedge.height / 2; y: 0 }
            PathArc { x: slider.width - wedge.height / 2; y: wedge.height; radiusX: wedge.height / 2; radiusY: wedge.height / 2 }
            PathLine { x: 0; y: wedge.height / 2 + 1 }
        }
    }
    Sample {
        width: parent.width
        height: 96
        ink: vectors
    }
    Slider {
        id: slider
        width: parent.width
        height: 32
        padding: 0
        from: root.from
        to: root.to
        value: Math.min(to, Math.max(from, root.value))
        stepSize: 1
        snapMode: Slider.SnapAlways
        hoverEnabled: true
        Accessible.name: "Brush size"
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                root.moved(event.key === Qt.Key_Home ? from : to);
                root.settled();
                event.accepted = true;
            }
        }
        onMoved: {
            root.moved(Math.round(value));
            if (!pressed)
                root.settled();
        }
        onPressedChanged: if (!pressed)
            root.settled()
        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Item {
            Wedge {
                y: (parent.height - height) / 2
                width: parent.width
                height: 10
                fill: win.edge
            }
            Item {
                y: (parent.height - height) / 2
                width: slider.handle.x + slider.handle.width / 2
                height: 10
                clip: true
                Wedge {
                    width: slider.width
                    height: 10
                    fill: win.accentColor
                }
            }
        }
        handle: Rectangle {
            width: 14
            height: 14
            radius: 7
            color: slider.visualFocus || slider.hovered ? win.moonlight : win.bright
            x: (slider.width - width) * slider.visualPosition
            y: (slider.height - height) / 2
            scale: slider.pressed ? 1.2 : slider.hovered ? 1.1 : 1
            Behavior on scale {
                NumberAnimation {
                    duration: win.dismissTime
                    easing.type: Easing.OutCubic
                }
            }
        }
    }
}
