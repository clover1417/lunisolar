import QtQuick
import QtQuick.Controls

Item {
    id: options
    readonly property bool roomy: win.width >= 1000
    readonly property bool narrow: win.width < 625
    readonly property bool tiny: win.width < 535 && !win.asset.audio && !studio.comparing
    width: optionsRow.width + 120
    height: 115
    component Option: Tool {
        visible: !!win.player
        required property string symbol
        required property string caption
        text: options.roomy || win.asset.audio ? caption : ""
        glyph: symbol
        labelSize: options.tiny ? 12 : options.narrow ? win.captionSize : win.labelSize
        hint: caption
        implicitWidth: text ? labelWidth + (options.roomy ? 23 : 14) : options.narrow ? win.smallTarget : win.optionTarget
        showHint: !text
        scale: down ? .94 : 1
    }
    component TrackButton: Option {
        id: trigger
        showHint: !text && !picker.visible
        required property bool subtitles
        symbol: subtitles ? "subtitle" : "music"
        caption: subtitles ? "Subtitles" : "Audio track"
        readonly property var tracks: (win.player ? win.player.tracks : []).filter(t => t.type === (subtitles ? "sub" : "audio"))
        readonly property string current: !win.player ? "no" : subtitles ? win.player.track : win.player.audioTrack
        selected: picker.visible || (subtitles && current !== "no" && current !== "")
        onClicked: {
            if (picker.visible)
                picker.close();
            else if (!tracks.length)
                win.toast(subtitles ? "No subtitles in this file" : "No audio in this file");
            else
                picker.open();
        }
        function description(track) {
            if (track.id === "no")
                return "Off";
            let parts = [];
            if (track.title)
                parts.push(track.title);
            if (track.lang && track.lang !== "und" && track.lang !== track.title)
                parts.push(track.lang.toUpperCase());
            if (!parts.length)
                parts.push((subtitles ? "Subtitle " : "Track ") + track.id);
            if (track.codec)
                parts.push(track.codec.toUpperCase());
            return parts.join("   ·   ");
        }
        function choose(id) {
            if (win.player)
                win.player.setValue(subtitles ? "sid" : "aid", id);
            picker.close();
        }
        ChoicePopup {
            id: picker
            x: (trigger.width - width) / 2
            y: trigger.height + 4
            width: 290
            height: Math.min(trackList.contentHeight || trackList.count * 41, win.height - 96, 328) + 2 * padding
            transformOrigin: Popup.Top
            onOpened: {
                trackList.currentIndex = Math.max(0, trackList.model.findIndex(t => t.id === trigger.current));
                trackList.forceActiveFocus();
            }
            contentItem: ListView {
                id: trackList
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: trigger.tracks.concat([
                    {
                        id: "no"
                    }
                ])
                Keys.onReturnPressed: trigger.choose(model[currentIndex].id)
                Keys.onEnterPressed: trigger.choose(model[currentIndex].id)
                Keys.onSpacePressed: trigger.choose(model[currentIndex].id)
                delegate: Tool {
                    id: choice
                    required property var modelData
                    required property int index
                    width: trackList.width
                    height: 41
                    selected: modelData.id === trigger.current
                    hint: trigger.description(modelData)
                    showHint: label.truncated
                    focusPolicy: Qt.NoFocus
                    scale: 1
                    onClicked: trigger.choose(modelData.id)
                    onHoveredChanged: if (hovered)
                        trackList.currentIndex = index
                    contentItem: Item {
                        LabelText {
                            id: label
                            anchors.verticalCenter: parent.verticalCenter
                            x: 12
                            width: parent.width - 48
                            elide: Text.ElideRight
                            text: choice.hint
                            color: choice.ListView.isCurrentItem ? win.accentColor : win.bright
                        }
                        Icon {
                            visible: choice.selected
                            glyph: "check"
                            ink: win.accentColor
                            anchors.right: parent.right
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                }
            }
        }
    }
    Row {
        id: optionsRow
        x: win.compact ? 7 : 14
        y: win.topInset
        spacing: options.roomy ? win.controlGap : 0
        Option {
            symbol: "reverse"
            caption: "Reverse"
            selected: !!win.player && win.player.reversed
            onClicked: win.both("play-direction", selected ? "forward" : "backward")
        }
        Option {
            symbol: "loop"
            caption: "Loop"
            selected: !!win.player && win.player.looping
            onClicked: win.both("loop-file", selected ? "no" : "inf")
        }
        TrackButton {
            subtitles: true
            visible: !!win.player && !win.asset.audio
        }
        TrackButton {
            subtitles: false
        }
        Tool {
            visible: !win.asset.audio
            glyph: "hide"
            implicitWidth: options.narrow ? win.smallTarget : win.optionTarget
            hint: "Hide controls   H"
            onClicked: win.toggleControls()
        }
    }
}
