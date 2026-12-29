import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Bar {
    id: transport
    component PlaybackTool: Tool {
        hintGap: transport.trimming ? 65 : 32
        property bool present: true
        property real presence: present ? 1 : 0
        Behavior on presence { Fade {} }
        visible: presence > 0
        enabled: present
        opacity: availability * presence
        width: implicitWidth * presence
    }
    component TimelineClock: LabelText {
        y: -height - 3
        leftPadding: 6
        rightPadding: 6
        topPadding: 2
        bottomPadding: 2
        font.weight: Font.DemiBold
        font.pixelSize: 15
        Rectangle {
            z: -1
            anchors.fill: parent
            color: win.panelColor
        }
    }
    visible: !!win.player
    floating: !win.asset.audio
    readonly property bool trimming: win.editing
    readonly property bool roomy: width >= 940 && (duration < 3600 || width >= 1020)
    readonly property bool compact: width < (trimming ? 680 : 630) || (width < 735 && duration >= 3600)
    readonly property bool sequence: win.asset.count > 1
    readonly property real edge: compact ? 16 : 28
    readonly property bool playing: !!win.player && !win.player.paused && !win.player.ended
    readonly property real duration: win.player ? win.player.duration : 0
    property var samples: []
    property bool previewing: false
    component Boundary: PlaybackTool {
        id: point
        required property bool start
        implicitWidth: transport.compact ? 80 : 110
        enabled: transport.duration > 0
        hint: start ? "Set start at playhead   I" : "Set end at playhead   O"
        onClicked: transport.mark(start)
        contentItem: Item {
            Column {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width
                spacing: 1
                LabelText {
                    width: parent.width
                    color: win.accentColor
                    font.pixelSize: 12
                    horizontalAlignment: Text.AlignHCenter
                    text: point.start ? "Start   I" : "End   O"
                }
                LabelText {
                    width: parent.width
                    color: point.fg
                    horizontalAlignment: Text.AlignHCenter
                    font.pixelSize: transport.compact ? (transport.duration >= 3600 ? 11 : 13) : 15
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 10
                    text: win.trimTime(point.start ? win.trimIn : win.trimOut)
                }
            }
        }
    }
    Connections {
        target: studio
        function onEnvelope(levels) {
            transport.samples = levels;
        }
        function onMediaChanged() {
            transport.samples = [];
            transport.previewing = false;
        }
    }
    function endPreview() {
        if (!previewing)
            return;
        previewing = false;
        const options = win.cfg.options || {};
        win.both("ab-loop-a", options["ab-loop-a"] || "no");
        win.both("ab-loop-b", options["ab-loop-b"] || "no");
    }
    function resetCut() {
        endPreview();
        win.trimIn = 0;
        win.trimOut = duration;
    }
    function mark(start) {
        if (!win.player || duration <= 0)
            return;
        const time = Math.max(0, Math.min(duration, win.player.position));
        if (start ? win.at(time) >= win.at(win.trimOut) : win.at(time) <= win.at(win.trimIn)) {
            win.toast(start ? "Start must be before end" : "End must be after start");
            return;
        }
        endPreview();
        if (start)
            win.trimIn = time;
        else
            win.trimOut = time;
    }
    function preview() {
        if (win.trimOut <= win.trimIn) {
            win.toast("End must follow start");
            return;
        }
        previewing = true;
        win.both("ab-loop-a", win.trimIn);
        win.both("ab-loop-b", win.trimOut);
        win.seek(win.player.reversed ? win.trimOut : win.trimIn, true);
        win.both("pause", "no");
    }

    property real cutPresence: trimming ? 1 : 0
    Behavior on cutPresence { Fade {} }
    onTrimmingChanged: if (!trimming)
        endPreview()
    Rail {
        id: scrub
        x: transport.edge - origin
        y: 1
        height: win.audioWave ? parent.height - 76 : 28
        peaks: win.audioWave ? transport.samples : []
        width: parent.width - 2 * x
        from: 0
        to: Math.max(.1, transport.duration)
        timeline: true
        tint: win.accentColor
        range: transport.trimming
        rangeStart: Math.max(0, win.trimIn / to)
        rangeEnd: Math.min(1, win.trimOut / to)
        buffer: win.player && win.player.buffered > 0 ? (win.player.position + win.player.buffered) / to : 0
        enabled: transport.duration > 0
        onMoved: if (!seekDelay.running)
            seekDelay.start()
        onPressedChanged: {
            if (pressed)
                transport.endPreview();
            else if (win.player) {
                seekDelay.stop();
                win.seek(value, true);
            }
        }
        Binding on value {
            when: !scrub.pressed
            value: win.player ? Math.min(scrub.to, win.player.position) : 0
        }
        Timer {
            id: seekDelay
            interval: 50
            onTriggered: if (scrub.pressed)
                win.seek(scrub.value, false)
        }
        TimelineClock {
            x: Math.min(scrub.width - width, Math.max(0, scrub.pointAt(scrub.cursorPosition) - width / 2))
            opacity: (scrub.hovered || scrub.pressed) && !transport.trimming ? 1 : 0
            text: win.fmt(scrub.cursorPosition * scrub.to)
            Behavior on opacity {
                NumberAnimation {
                    duration: win.responseTime
                }
            }
        }
        TimelineClock {
            opacity: transport.cutPresence
            anchors.horizontalCenter: parent.horizontalCenter
            text: win.trimTime(win.player ? win.player.position : 0) + "     Clip  " + win.trimTime(win.trimOut - win.trimIn)
            font.pixelSize: transport.compact ? win.captionSize : win.labelSize
        }
        Repeater {
            model: 2
            Item {
                id: handle
                enabled: transport.trimming
                visible: opacity > 0
                opacity: transport.cutPresence
                required property int index
                readonly property bool start: index === 0
                readonly property real point: start ? win.trimIn : win.trimOut
                width: 26
                height: 30
                x: scrub.pointAt(point / scrub.to) - (start ? width - 5 : 5)
                y: -1
                z: dragHandle.pressed ? 2 : 1
                Rectangle {
                    x: handle.start ? parent.width - 5 - width : 5
                    anchors.verticalCenter: parent.verticalCenter
                    width: 12
                    height: dragHandle.containsMouse || dragHandle.pressed ? 28 : 23
                    color: dragHandle.containsMouse || dragHandle.pressed ? win.moonlight : win.accentColor
                    Behavior on color { ColorAnimation { duration: win.responseTime } }
                    Rectangle {
                        anchors.centerIn: parent
                        width: 2
                        height: 12
                        color: win.canvasColor
                    }
                    Behavior on height {
                        NumberAnimation {
                            duration: win.dismissTime
                        }
                    }
                }
                MouseArea {
                    id: dragHandle
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.SizeHorCursor
                    preventStealing: true
                    property real offset
                    onPressed: m => {
                        transport.endPreview();
                        win.both("pause", "yes");
                        offset = mapToItem(scrub, m.x, m.y).x - scrub.pointAt(handle.point / scrub.to);
                    }
                    onPositionChanged: m => {
                        if (!pressed)
                            return;
                        const time = scrub.fractionAt(mapToItem(scrub, m.x, m.y).x - offset) * scrub.to;
                        if (handle.start)
                            win.trimIn = Math.max(0, Math.min(win.trimOut - .01, time));
                        else
                            win.trimOut = Math.min(scrub.to, Math.max(win.trimIn + .01, time));
                        if (!updateFrame.running)
                            updateFrame.start();
                    }
                    onReleased: {
                        updateFrame.stop();
                        win.seek(handle.point, true);
                    }
                    Timer {
                        id: updateFrame
                        interval: 50
                        onTriggered: win.seek(handle.point, true)
                    }
                }
            }
        }
    }
    Item {
        id: left
        x: transport.edge - 8
        width: middle.x - x
        height: win.toolTarget
        anchors.verticalCenter: middle.verticalCenter
        opacity: 1 - transport.cutPresence
        enabled: !transport.trimming
        Item {
            id: audio
            height: parent.height
            readonly property real extent: Math.max(0, Math.min(104, left.width - speaker.width - 2 * win.controlGap - (transport.roomy ? clock.width : 0)))
            readonly property bool expanded: mouse.hovered || speaker.visualFocus || volume.visualFocus || volume.pressed
            property real opened: expanded ? 1 : 0
            width: speaker.width + extent * opened
            Behavior on opened { Fade {} }
            HoverHandler {
                id: mouse
            }
            PlaybackTool {
                id: speaker
                glyph: win.player && win.player.muted ? "mute" : "sound"
                implicitWidth: transport.compact ? win.smallTarget - 4 : win.toolTarget
                hint: "Mute   M"
                showHint: false
                onClicked: win.player.command(["cycle", "mute"])
            }
            Rail {
                id: volume
                anchors.verticalCenter: parent.verticalCenter
                x: speaker.width
                width: audio.extent
                opacity: transport.roomy ? audio.opened : Math.max(0, 2 * audio.opened - 1)
                visible: opacity > 0
                enabled: audio.expanded
                transform: Scale { xScale: audio.opened }
                tint: win.accentColor
                from: 0
                to: 100
                stepSize: 1
                value: win.player ? win.player.volume : 0
                Accessible.name: "Volume"
                onMoved: {
                    if (win.player.muted)
                        win.player.setValue("mute", "no");
                    win.player.setValue("volume", Math.round(value));
                }
            }
        }
        Row {
            id: clock
            x: transport.roomy ? audio.width + win.controlGap : speaker.width
            height: parent.height
            spacing: transport.roomy ? win.controlGap : 1
            opacity: transport.roomy ? 1 : Math.max(0, 1 - 2 * audio.opened)
            LabelText {
                text: win.fmt(scrub.value)
                color: win.bright
                leftPadding: transport.roomy ? 12 : 8
                font.pixelSize: transport.compact ? win.captionSize : win.labelSize
                font.weight: Font.DemiBold
                anchors.verticalCenter: parent.verticalCenter
            }
            LabelText {
                visible: transport.width >= 570 || transport.duration < 3600
                text: transport.duration > 0 ? " / " + win.fmt(scrub.to) : "Live"
                color: win.soft
                font.pixelSize: transport.compact ? win.captionSize : win.labelSize
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
    Row {
        x: left.x
        anchors.verticalCenter: left.verticalCenter
        spacing: clock.spacing
        enabled: transport.trimming
        visible: opacity > 0
        opacity: transport.cutPresence
        Boundary { start: true }
        Boundary { start: false }
    }
    Row {
        id: middle
        anchors.horizontalCenter: parent.horizontalCenter
        y: parent.height - 67
        spacing: transport.compact ? 1 : transport.width > 760 ? 19 : 9
        PlaybackTool {
            glyph: transport.trimming ? "prev" : "back"
            present: transport.trimming || transport.sequence
            hint: transport.trimming ? "Previous frame   ," : "Previous file   Page Up"
            size: 25
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: transport.compact ? win.smallTarget - 2 : win.toolTarget
            onClicked: transport.trimming ? win.movePlayhead(["frame-back-step"]) : win.browse(-1)
        }
        PlaybackTool {
            glyph: transport.playing ? "pause" : "play"
            size: 38
            implicitWidth: 54
            implicitHeight: 54
            hint: transport.playing ? "Pause   Space" : transport.trimming ? "Preview clip   Space" : "Play   Space"
            onClicked: win.playPause()
        }
        PlaybackTool {
            glyph: transport.trimming ? "next" : "skip"
            present: transport.trimming || transport.sequence
            hint: transport.trimming ? "Next frame   ." : "Next file   Page Down"
            size: 25
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: transport.compact ? win.smallTarget - 2 : win.toolTarget
            onClicked: transport.trimming ? win.movePlayhead(["frame-step"]) : win.browse(1)
        }
    }
    Row {
        anchors.right: parent.right
        anchors.rightMargin: transport.edge - 9
        anchors.verticalCenter: middle.verticalCenter
        spacing: transport.roomy ? 7 : 0
        PlaybackTool {
            id: rate
            text: (win.player ? Math.round(win.player.speed * 100) / 100 : 1) + "×"
            present: !transport.trimming || !transport.compact
            implicitWidth: transport.compact ? 48 : 65
            selected: speeds.visible
            hint: "Playback speed"
            showHint: !speeds.visible
            onClicked: speeds.visible ? speeds.close() : speeds.open()
            function setRate(value) {
                win.both("speed", Math.max(.25, Math.min(3, Math.round(value * 20) / 20)));
            }
            WheelHandler {
                onWheel: event => {
                    rate.setRate(win.player.speed + Math.sign(event.angleDelta.y) * .05);
                    event.accepted = true;
                }
            }
            ChoicePopup {
                id: speeds
                x: (rate.width - width) / 2
                y: -height - 31
                transformOrigin: Popup.Bottom
                padding: 4
                onOpened: {
                    let nearest = 0;
                    for (let i = 1; i < presets.count; i++)
                        if (Math.abs(presets.model[i] - win.player.speed) < Math.abs(presets.model[nearest] - win.player.speed))
                            nearest = i;
                    presets.itemAt(nearest).forceActiveFocus(rate.visualFocus ? Qt.TabFocusReason : Qt.OtherFocusReason);
                }
                contentItem: Row {
                    Repeater {
                        id: presets
                        model: [.5, 1, 1.25, 1.5, 2]
                        Tool {
                            required property real modelData
                            required property int index
                            implicitWidth: 56
                            implicitHeight: 38
                            text: modelData + "×"
                            selected: !!win.player && win.player.speed === modelData
                            onClicked: {
                                rate.setRate(modelData);
                                speeds.close();
                            }
                            Keys.onLeftPressed: presets.itemAt((index + presets.count - 1) % presets.count).forceActiveFocus(Qt.TabFocusReason)
                            Keys.onRightPressed: presets.itemAt((index + 1) % presets.count).forceActiveFocus(Qt.TabFocusReason)
                        }
                    }
                }
            }
        }
        PlaybackTool {
            present: transport.trimming
            glyph: "undo"
            hint: "Reset cut"
            enabled: present && win.hasCut
            onClicked: transport.resetCut()
        }
        PlaybackTool {
            glyph: transport.trimming ? "check" : "trim"
            hint: transport.trimming ? "Finish trimming" : "Trim   Ctrl+E"
            implicitWidth: transport.compact ? win.smallTarget - 2 : win.toolTarget
            visible: win.enabledFeature("annotation")
            selected: win.hasCut
            onClicked: win.openEdit()
        }
        PlaybackTool {
            glyph: "save"
            present: transport.trimming && win.enabledFeature("export")
            text: transport.roomy ? "Export" : ""
            accent: true
            enabled: present && !studio.busy && win.trimOut > win.trimIn
            hint: "Export clip   Ctrl+S"
            onClicked: win.save()
        }
        PlaybackTool {
            glyph: "fullscreen"
            implicitWidth: transport.compact ? win.smallTarget - 2 : win.toolTarget
            present: !transport.trimming
            hint: "Fullscreen   F11"
            onClicked: win.toggleFull()
        }
        PlaybackTool {
            glyph: "more"
            implicitWidth: transport.compact ? win.smallTarget - 2 : win.toolTarget
            present: !transport.trimming
            hint: "More actions"
            onClicked: win.showMenu()
        }
    }
}
