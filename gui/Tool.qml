import QtQuick
import QtQuick.Controls

AbstractButton {
    id: btn
    property string glyph
    property string hint
    property bool selected: false
    property bool accent: false
    property bool primary: false
    property bool danger: false
    property bool showHint: true
    property bool hintBeside: false
    property real hintGap: 3
    property bool motion: win.motion
    property int size: win.glyphSize
    property int labelSize: win.labelSize
    readonly property bool immediate: win.editing && win.imageReady
    onHoveredChanged: {
        if (hovered && showHint && hint)
            win.pointedTool = btn;
        else if (win.pointedTool === btn)
            win.pointedTool = null;
    }
    onVisualFocusChanged: if (visualFocus) {
        win.pointedTool = null;
        idle.wake();
    }
    onDownChanged: if (down)
        idle.wake()
    Keys.onReturnPressed: e => clickByKey(e)
    Keys.onEnterPressed: e => clickByKey(e)
    function clickByKey(event) {
        if (!enabled || !visible || event.isAutoRepeat)
            return;
        if (checkable)
            toggle();
        clicked();
    }
    property color fg: danger ? win.destructiveColor : hovered || visualFocus ? win.moonlight : primary || accent || selected ? win.accentColor : win.bright
    Accessible.name: hint || text
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    implicitWidth: text ? content.implicitWidth + (accent ? 32 : 19) : win.toolTarget
    readonly property real labelWidth: content.implicitWidth
    implicitHeight: win.toolTarget
    property real disabledOpacity: .32
    property real availability: enabled ? 1 : disabledOpacity
    opacity: availability
    Behavior on availability {
        NumberAnimation {
            duration: btn.motion ? win.revealTime : 0
            easing.type: btn.enabled ? Easing.OutCubic : Easing.InCubic
        }
    }
    scale: down ? (text ? .975 : .92) : 1
    Behavior on scale {
        NumberAnimation {
            duration: btn.motion ? (btn.down ? win.pressTime : win.dismissTime) : 0
            easing.type: Easing.OutCubic
        }
    }
    Behavior on fg {
        ColorAnimation {
            duration: btn.motion ? win.dismissTime : 0
        }
    }
    background: Rectangle {
        color: btn.down ? win.controlPress : (btn.hovered || btn.visualFocus) && btn.enabled ? win.controlHover : "transparent"
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            width: parent.width - 2 * win.controlGap
            height: 2
            color: btn.fg
            opacity: btn.visualFocus ? 1 : 0
            Behavior on opacity { Fade {} }
        }
        Behavior on color {
            ColorAnimation {
                duration: btn.motion ? (btn.down ? win.pressTime : win.dismissTime) : 0
                easing.type: Easing.OutCubic
            }
        }
    }
    contentItem: Item {
        Row {
            id: content
            anchors.centerIn: parent
            spacing: 8
            Icon {
                visible: btn.glyph.length > 0
                width: btn.size
                height: btn.size
                glyph: btn.glyph
                ink: btn.fg
                anchors.verticalCenter: parent.verticalCenter
                onGlyphChanged: if (btn.motion && visible && (glyph === "play" || glyph === "pause"))
                    swap.restart()
                NumberAnimation on scale {
                    id: swap
                    running: false
                    from: .82
                    to: 1
                    duration: win.revealTime
                    easing.type: Easing.OutCubic
                }
            }
            LabelText {
                visible: btn.text.length > 0
                text: btn.text
                color: btn.fg
                font.pixelSize: btn.labelSize
                font.weight: Font.DemiBold
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
    ToolTip {
        id: tip
        x: btn.hintBeside ? btn.width : (btn.width - width) / 2
        y: btn.hintBeside ? (btn.height - btn.bottomPadding - height) / 2 : -height - btn.hintGap
        delay: btn.visualFocus ? 0 : btn.hintBeside ? 65 : 135
        visible: btn.enabled && btn.visible && btn.showHint && (btn.visualFocus && !win.pointedTool || btn.hovered && win.pointedTool === btn) && !btn.down && !!btn.hint
        text: btn.hint
        width: Math.min(implicitWidth, win.width - 20)
        padding: 9
        horizontalPadding: 13
        contentItem: LabelText {
            elide: Text.ElideMiddle
            text: tip.text
            color: win.bright
            font.pixelSize: win.captionSize
            font.weight: Font.DemiBold
        }
        background: Rectangle {
            color: win.raised
        }
        exit: Transition {
            Fade {
                property: "opacity"
                to: 0
                duration: btn.immediate || btn.visualFocus || !btn.enabled ? 0 : win.responseTime
            }
        }
        enter: Transition {
            NumberAnimation {
                property: "opacity"
                from: 0
                to: 1
                duration: btn.immediate || btn.visualFocus ? 0 : win.responseTime
            }
        }
    }
}
