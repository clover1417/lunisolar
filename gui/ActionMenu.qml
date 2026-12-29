import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

Item {
    id: context
    readonly property bool recording: actions.page === "Record"
    readonly property bool movie: !!win.player
    readonly property bool photo: win.imageReady
    readonly property bool audio: !!win.asset.audio
    readonly property bool annotate: win.enabledFeature("annotation")
    readonly property real gutter: 9
    readonly property real pane: Math.min(292, width - 24)
    readonly property bool shortView: height < 475
    Connections {
        target: win
        function onPanelChanged() {
            if (win.motion && win.quickActions)
                swap.restart();
            list.contentY = 0;
        }
    }
    function back() {
        win.panel = "";
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onClicked: context.back()
    }
    function navigate(forward) {
        const seen = new Set();
        let item = win.activeFocusItem || context;
        do {
            seen.add(item);
            item = item.nextItemInFocusChain(forward);
            if (item && item.menuEntry && item.visible && item.enabled) {
                item.forceActiveFocus(Qt.TabFocusReason);
                return;
            }
        } while (item && !seen.has(item))
    }
    focus: true
    Component.onCompleted: forceActiveFocus()
    Keys.onEscapePressed: back()
    Keys.onUpPressed: navigate(false)
    Keys.onDownPressed: navigate(true)
    Keys.onTabPressed: navigate(true)
    Keys.onBacktabPressed: navigate(false)
    component Named: Tool {
        readonly property bool menuEntry: true
        Icon {
            visible: (parent.glyph === "record" && !context.recording) || parent.glyph === "modules"
            glyph: "next"
            ink: win.soft
            width: 16
            height: width
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
        }
        leftPadding: 13
        onActiveFocusChanged: if (activeFocus) {
            let y = mapToItem(stack, 0, 0).y;
            list.contentY = Math.max(0, Math.min(y, Math.max(list.contentY, y + height - list.height)));
        }
        implicitWidth: parent.width
        implicitHeight: context.shortView ? 36 : 42
        size: 21
        scale: 1
        hint: text
        showHint: false
        contentItem: Row {
            spacing: 14
            Icon {
                width: 21
                height: 21
                anchors.verticalCenter: parent.verticalCenter
                glyph: parent.parent.glyph
                ink: parent.parent.fg
            }
            LabelText {
                text: parent.parent.text
                color: parent.parent.fg
                font.pixelSize: 15
                font.weight: Font.Medium
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
    Rectangle {
        id: panel
        readonly property bool atPointer: win.actionOrigin.x >= 0
        x: atPointer ? Math.min(Math.max(10, win.actionOrigin.x), context.width - width - 10) : context.width - width - 16
        y: Math.max(10, Math.min(context.height - height - 10, atPointer ? win.actionOrigin.y : context.height - height - 72))
        width: context.pane
        height: Math.min(stack.implicitHeight + 2 * context.gutter, context.height - 20)
        color: win.panelColor
        Behavior on height {
            enabled: actions.status === Loader.Ready && win.motion
            NumberAnimation {
                duration: win.revealTime
                easing.type: Easing.OutCubic
            }
        }
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
        }
        Flickable {
            id: list
            anchors.fill: parent
            anchors.margins: context.gutter
            contentHeight: stack.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            ScrollBar.vertical: ScrollBar {
                policy: size < 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                hoverEnabled: true
                palette.mid: hovered ? win.soft : win.edge
                palette.dark: win.accentColor
            }
            Column {
                id: stack
                transform: Translate {
                    id: shift
                }
                width: list.width
                spacing: 4
                RowLayout {
                    x: 13
                    width: parent.width - 13
                    visible: context.recording || !!win.asset.name
                    LabelText {
                        Layout.fillWidth: true
                        text: context.recording ? "Record" : win.asset.name
                        elide: Text.ElideMiddle
                        font.pixelSize: 15
                        color: win.soft
                        font.weight: Font.DemiBold
                    }
                    Tool {
                        glyph: "close"
                        hint: "Close   Esc"
                        onClicked: context.back()
                    }
                }
                Column {
                    visible: context.recording
                    width: parent.width
                    Named {
                        visible: context.movie || context.photo
                        glyph: "return"
                        text: "Back"
                        onClicked: win.panel = "Actions"
                    }
                    Repeater {
                        model: [
                            ["screen", "Record setup", ["record", "setup"]],
                            ["record", "Record now", ["record", "now"]],
                            ["microphone", "Voice recorder", ["voice"]],
                            ["camera", "Camera", ["camera"]]
                        ]
                        Named {
                            required property var modelData
                            glyph: modelData[0]
                            text: modelData[1]
                            onClicked: {
                                context.back();
                                studio.newWindow(modelData[2]);
                            }
                        }
                    }
                }
                Column {
                    visible: !context.recording
                    width: parent.width
                    Named {
                        glyph: "grid"
                        text: "Library"
                        visible: !context.photo && (!context.movie || context.audio || win.asset.count <= 1 || win.editing)
                        onClicked: win.panel = "Files"
                    }
                    Named {
                        glyph: "info"
                        text: "File information"
                        visible: context.movie && win.enabledFeature("metadata")
                        onClicked: studio.request("info", ["--json"])
                    }
                    Named {
                        glyph: "trim"
                        text: "Trim"
                        visible: context.movie && context.annotate && controls.item && controls.item.compact && !win.editing
                        onClicked: win.openEdit()
                    }
                    Named {
                        glyph: "subtitle"
                        visible: context.movie && !!win.player.subText
                        text: "Copy subtitle"
                        onClicked: studio.copyText(win.player.subText)
                    }
                    Named {
                        glyph: "music"
                        text: "Transcribe"
                        visible: context.audio && win.enabledFeature("transcribe") && (win.cfg.providers || []).indexOf("transcribe") >= 0
                        onClicked: studio.request("transcribe")
                    }
                    Named {
                        glyph: "save"
                        text: context.photo ? "Save copy" : "Export a copy"
                        visible: context.photo ? !studio.dirty : context.movie && win.enabledFeature("export") && !win.editing
                        onClicked: {
                            context.back();
                            win.save();
                        }
                    }
                    Named {
                        glyph: "undo"
                        visible: context.photo && studio.canUndo
                        text: "Revert edits"
                        onClicked: win.confirm(() => {
                            studio.revert();
                            context.back();
                        })
                    }
                    Named {
                        glyph: "record"
                        text: "Record"
                        visible: win.canRecord && (context.photo || context.movie)
                        onClicked: win.panel = "Record"
                    }
                    Rectangle {
                        x: 10
                        width: parent.width - 20
                        color: win.edge
                        height: 1
                    }
                    Named {
                        glyph: "settings"
                        text: "Preferences"
                        onClicked: {
                            context.back();
                            studio.openSettings();
                        }
                    }
                    Named {
                        glyph: "modules"
                        text: "Modules and extensions"
                        onClicked: win.panel = "Modules"
                    }
                }
            }
        }
    }
    NumberAnimation {
        id: swap
        target: shift
        property: "x"
        from: 12
        to: 0
        duration: win.revealTime
        easing.type: Easing.OutQuart
    }
}
