import QtQuick
import QtQuick.Controls

Slider {
    id: slider
    property bool timeline: false
    property bool range: false
    property real rangeStart: 0
    property real rangeEnd: 1
    property var peaks: []
    readonly property bool waveform: peaks.length > 0
    property real buffer: 0
    property real zero: from
    readonly property real zeroPosition: (zero - from) / Math.max(1e-6, to - from)
    property color tint: win.bright
    readonly property real thumbSize: win.font.pixelSize
    readonly property real origin: leftPadding + thumbSize / 2
    readonly property real travel: Math.max(0, availableWidth - thumbSize)
    readonly property real cursorPosition: pressed ? visualPosition : fractionAt(tracker.point.position.x)
    function fractionAt(x) {
        return Math.max(0, Math.min(1, (x - origin) / Math.max(1, travel)));
    }
    function pointAt(fraction) {
        return origin + travel * fraction;
    }
    hoverEnabled: true
    onMoved: idle.wake()
    padding: 0
    implicitHeight: 28
    HoverHandler {
        id: tracker
        cursorShape: Qt.PointingHandCursor
    }
    background: Rectangle {
        opacity: slider.waveform ? 0 : 1
        x: slider.origin
        y: (slider.height - height) / 2
        width: slider.travel
        height: slider.pressed || slider.hovered ? 6 : 3.5
        radius: height / 2
        Behavior on height {
            NumberAnimation {
                duration: win.revealTime
                easing.type: Easing.OutCubic
            }
        }
        color: win.translucent(win.bright, .28)
        Rectangle {
            color: win.translucent(win.bright, .34)
            visible: !slider.range
            height: parent.height
            radius: parent.radius
            width: parent.width * Math.min(1, slider.buffer)
        }
        Rectangle {
            x: parent.width * (slider.range ? slider.rangeStart : Math.min(slider.zeroPosition, slider.visualPosition))
            width: parent.width * (slider.range ? Math.max(0, slider.rangeEnd - slider.rangeStart) : Math.abs(slider.visualPosition - slider.zeroPosition))
            height: parent.height
            radius: parent.radius
            color: slider.range ? win.accentColor : slider.tint
        }
    }
    Item {
        id: sound
        visible: slider.waveform
        x: slider.origin
        width: slider.travel
        height: slider.height
        readonly property int count: Math.min(144, Math.floor(width / 7))
        Repeater {
            model: sound.visible ? sound.count : 0
            Rectangle {
                required property int index
                readonly property real level: {
                    let lo = Math.floor(index * slider.peaks.length / sound.count);
                    let hi = Math.floor((index + 1) * slider.peaks.length / sound.count);
                    let peak = 0;
                    for (let i = lo; i < hi; i++)
                        peak = Math.max(peak, slider.peaks[i]);
                    return peak;
                }
                width: (sound.width / sound.count) * .48
                height: Math.max(3, level * sound.height * .96)
                anchors.verticalCenter: parent.verticalCenter
                radius: width / 2
                x: index * sound.width / sound.count
                color: index / sound.count <= slider.visualPosition ? win.accentColor : slider.hovered && index / sound.count <= slider.cursorPosition ? win.bright : win.muted
            }
        }
        transform: Scale {
            id: rise
            origin.y: sound.height / 2
        }
        onVisibleChanged: if (visible && win.motion)
            lift.restart()
        NumberAnimation {
            id: lift
            target: rise
            property: "yScale"
            from: 0
            to: 1
            duration: 420
            easing.type: Easing.OutQuart
        }
    }
    handle: Rectangle {
        visible: !slider.waveform
        width: slider.thumbSize
        height: width
        radius: width / 2
        scale: slider.pressed ? 1.25 : slider.hovered || slider.visualFocus ? 1 : slider.timeline ? .68 : .76
        Behavior on scale {
            NumberAnimation {
                duration: win.revealTime
                easing.type: Easing.OutBack
            }
        }
        color: slider.timeline && !slider.hovered && !slider.pressed ? slider.tint : win.bright
        Behavior on color { ColorAnimation { duration: win.responseTime } }
        x: slider.pointAt(slider.visualPosition) - width / 2
        y: (slider.height - height) / 2
    }
}
