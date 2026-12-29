import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: panelContent
    readonly property bool information: side.page === "File information"
    property bool details: false
    readonly property var facts: information ? fileFacts() : []
    function fileFacts() {
        let data;
        try {
            data = JSON.parse(win.resultText);
        } catch (_) {
            return [];
        }
        const fmt = data.format || {};
        const streams = data.streams || [];
        const v = streams.find(s => s.codec_type === "video" && !(s.disposition && s.disposition.attached_pic)) || {};
        const a = streams.find(s => s.codec_type === "audio") || {};
        let rows = [["Format", String(win.asset.format || fmt.format_name || "").toUpperCase()]];
        if (v.width && v.height)
            rows.push(["Dimensions", v.width + " × " + v.height]);
        if (fmt.size) {
            const units = ["bytes", "KB", "MB", "GB", "TB"];
            let size = Number(fmt.size), index = 0;
            while (size >= 1000 && index < units.length - 1) {
                size /= 1000;
                index++;
            }
            rows.push(["File size", size.toFixed(index ? 1 : 0) + " " + units[index]]);
        }
        if (fmt.duration)
            rows.push(["Duration", win.fmt(Number(fmt.duration))]);
        if (win.asset.video && v.codec_name)
            rows.push(["Video", v.codec_name.toUpperCase()]);
        if (win.asset.video && v.avg_frame_rate) {
            const rate = v.avg_frame_rate.split("/");
            if (Number(rate[0]) && Number(rate[1]))
                rows.push(["Frame rate", Math.round(100 * rate[0] / rate[1]) / 100 + " fps"]);
        }
        if (v.pix_fmt)
            rows.push(["Pixel format", v.pix_fmt.toUpperCase()]);
        if (a.codec_name)
            rows.push(["Audio", a.codec_name.toUpperCase()]);
        if (a.sample_rate)
            rows.push(["Sample rate", a.sample_rate / 1000 + " kHz"]);
        if (a.channels)
            rows.push(["Channels", String(a.channels)]);
        return rows;
    }
    onInformationChanged: details = false
    color: win.panelColor
    LabelText {
        x: 18
        y: 17
        width: parent.width - (side.page === "Files" ? 120 : 72)
        elide: Text.ElideRight
        text: side.page === "Files" ? "Library" : side.page
        font.weight: Font.DemiBold
        font.pixelSize: 20
        font.letterSpacing: -.6
    }
    Tool {
        visible: side.page === "Files"
        glyph: "folder"
        hint: "Open folder"
        anchors.right: parent.right
        anchors.rightMargin: 57
        y: 10
        onClicked: win.chooseFolder()
    }
    Tool {
        glyph: "close"
        hint: "Close   Esc"
        anchors.right: parent.right
        anchors.margins: 9
        y: 9
        onClicked: win.panel = ""
    }
    Row {
        id: libraryActions
        readonly property bool roomy: panelContent.width >= 345 && !studio.comparing
        x: 9
        y: 58
        visible: side.page === "Files"
        spacing: 0
        Tool {
            text: libraryActions.roomy ? "Open" : ""
            glyph: "image"
            hint: "Open media   Ctrl+O"
            onClicked: win.filePicker(false)
        }
        Tool {
            text: libraryActions.roomy ? "Paste" : ""
            glyph: "paste"
            hint: "Paste an image"
            onClicked: win.confirm(() => studio.paste())
        }
        Tool {
            visible: win.enabledFeature("comparison")
            text: studio.comparing ? "End comparison" : "Compare"
            glyph: "compare"
            hint: studio.comparing ? "End comparison" : "Choose a second picture"
            accent: studio.comparing
            onClicked: {
                win.panel = "";
                if (studio.comparing)
                    studio.compare("");
                else
                    win.filePicker(true);
            }
        }
    }
    Tool {
        id: slideshow
        x: 9
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 10
        visible: side.page === "Files" && win.imageReady && !win.editing && win.asset.count > 1
        glyph: win.loopingSlides ? "pause" : "play"
        text: win.loopingSlides ? "Stop slideshow" : "Slideshow"
        onClicked: {
            win.loopingSlides = !win.loopingSlides;
            win.panel = "";
        }
    }
    ListView {
        id: listing
        visible: side.page === "Files"
        clip: true
        anchors.fill: parent
        anchors.topMargin: 110
        anchors.bottomMargin: slideshow.visible ? 60 : 10
        anchors.margins: 10
        model: visible ? studio.names : []
        currentIndex: win.asset.index
        Component.onCompleted: if (visible)
            Qt.callLater(() => listing.positionViewAtIndex(win.asset.index, ListView.Center))
        delegate: Tool {
            id: entry
            required property string modelData
            required property int index
            readonly property bool movie: /\.(mp4|mkv|webm|avi|m4v|mov)$/i.test(modelData)
            selected: index === win.asset.index
            implicitHeight: 76
            scale: 1
            showHint: false
            Accessible.name: modelData
            width: listing.width - 6
            leftPadding: 9
            Rectangle {
                width: 3
                height: 42
                anchors.verticalCenter: parent.verticalCenter
                color: win.accentColor
                opacity: entry.selected ? 1 : 0
                Behavior on opacity {
                    NumberAnimation { duration: win.responseTime }
                }
            }
            contentItem: RowLayout {
                spacing: 13
                Item {
                    Layout.preferredWidth: Math.min(106, listing.width * .36)
                    Layout.preferredHeight: 60
                    Icon {
                        visible: thumb.status !== Image.Ready || thumb.sourceSize.width < 2
                        anchors.centerIn: parent
                        glyph: entry.movie ? "play" : thumb.source.toString() ? "image" : "music"
                        ink: entry.fg
                    }
                    Image {
                        id: thumb
                        anchors.fill: parent
                        source: studio.preview(entry.index)
                        asynchronous: true
                        fillMode: Image.PreserveAspectFit
                        opacity: status === Image.Ready ? 1 : 0
                        scale: entry.hovered ? 1.07 : 1
                        Behavior on opacity {
                            NumberAnimation {
                                duration: win.revealTime
                            }
                        }
                        Behavior on scale {
                            NumberAnimation {
                                duration: win.revealTime
                                easing.type: Easing.OutCubic
                            }
                        }
                    }
                }
                LabelText {
                    Layout.fillWidth: true
                    text: entry.modelData
                    wrapMode: Text.WrapAnywhere
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    color: entry.fg
                    font.weight: entry.selected ? Font.DemiBold : Font.Normal
                }
            }
            onClicked: {
                const selectedIndex = index;
                if (entry.selected)
                    win.panel = "";
                else
                    win.confirm(() => studio.select(selectedIndex));
            }
        }
        ScrollBar.vertical: PanelScroll {}
    }
    component PanelScroll: ScrollBar {
        policy: size < 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        hoverEnabled: true
        palette.mid: hovered ? win.soft : win.edge
        palette.dark: win.accentColor
    }
    Flickable {
        id: moduleView
        anchors.fill: parent
        anchors.topMargin: 56
        anchors.margins: 14
        visible: side.page === "Modules"
        clip: true
        contentHeight: mods.height
        contentWidth: width
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: PanelScroll {}
        Connections {
            target: win
            function onActiveFocusItemChanged() {
                const item = win.activeFocusItem;
                if (!moduleView.visible || !item || item.parent !== mods)
                    return;
                const bottom = item.y + item.height;
                if (item.y < moduleView.contentY)
                    moduleView.contentY = Math.max(0, item.y - 8);
                else if (bottom > moduleView.contentY + moduleView.height)
                    moduleView.contentY = Math.min(moduleView.contentHeight, bottom + 8) - moduleView.height;
            }
        }
        Column {
            id: mods
            width: parent.width - 8
            spacing: 1
            Repeater {
                model: ["Media", "image", "playback", "streaming", "terminal", "Editing", "annotation", "text", "export", "color", "Services", "visual_search", "comparison", "metadata", "transcribe", "extensions"]
                delegate: Tool {
                    id: switcher
                    required property string modelData
                    readonly property bool section: modelData[0] === modelData[0].toUpperCase()
                    readonly property bool available: (win.cfg.missing || []).indexOf(modelData) < 0
                    readonly property string label: modelData === "image" ? "Images" : modelData.charAt(0).toUpperCase() + modelData.slice(1).replace("_", " ")
                    width: parent.width
                    height: section ? 40 : 42
                    scale: 1
                    opacity: 1
                    enabled: !section && available
                    selected: enabled && win.configured[modelData] !== false
                    Accessible.role: section ? Accessible.Heading : Accessible.CheckBox
                    Accessible.name: available ? label : label + ", unavailable"
                    Accessible.checkable: !section
                    Accessible.checked: selected
                    leftPadding: 9
                    rightPadding: 6
                    contentItem: RowLayout {
                        LabelText {
                            Layout.fillWidth: true
                            topPadding: switcher.section ? 10 : 0
                            font.pixelSize: 15
                            font.weight: switcher.section ? Font.DemiBold : Font.Normal
                            color: switcher.section ? win.accentColor : switcher.available ? win.bright : win.soft
                            text: switcher.label
                            elide: Text.ElideRight
                        }
                        LabelText {
                            visible: !switcher.available
                            color: win.soft
                            text: "Unavailable"
                            font.pixelSize: 13
                        }
                        Rectangle {
                            visible: switcher.enabled
                            implicitHeight: 20
                            implicitWidth: 35
                            radius: 10
                            color: switcher.selected ? win.accentColor : win.edge
                            Behavior on color {
                                ColorAnimation { duration: win.responseTime }
                            }
                            Rectangle {
                                x: switcher.selected ? 18 : 3
                                y: 3
                                width: 14
                                height: 14
                                radius: 7
                                color: switcher.selected ? win.panelColor : win.bright
                                Behavior on x {
                                    NumberAnimation {
                                        duration: win.revealTime
                                        easing.type: Easing.OutCubic
                                    }
                                }
                            }
                        }
                    }
                    onClicked: win.updateModule(modelData, !selected)
                }
            }
            LabelText {
                text: "Changes apply on next launch"
                color: win.soft
                font.pixelSize: 13
                topPadding: 15
            }
            Tool {
                text: "Preferences"
                glyph: "settings"
                onClicked: studio.openSettings()
            }
            LabelText {
                text: win.extensionNames.length ? "Extensions" : "No extensions configured"
                color: win.soft
            }
            Repeater {
                model: win.extensionNames
                Tool {
                    required property string modelData
                    text: modelData
                    enabled: win.ready
                    onClicked: studio.request("ext:" + modelData)
                }
            }
        }
    }
    Flickable {
        id: summary
        visible: panelContent.information && !panelContent.details && panelContent.facts.length > 0
        anchors.fill: parent
        anchors.margins: 20
        anchors.topMargin: 65
        anchors.bottomMargin: 104
        clip: true
        contentWidth: width
        contentHeight: meta.implicitHeight
        ScrollBar.vertical: PanelScroll {}
        Column {
            id: meta
            width: parent.width - 8
            spacing: 16
            RowLayout {
                width: parent.width
                spacing: 14
                Image {
                    source: summary.visible && !win.asset.remote && !win.asset.audio ? studio.preview(win.asset.index) : ""
                    sourceSize.width: 160
                    sourceSize.height: 112
                    visible: status === Image.Ready
                    asynchronous: true
                    Layout.preferredWidth: 76
                    Layout.preferredHeight: 52
                    fillMode: Image.PreserveAspectFit
                }
                LabelText {
                    Layout.fillWidth: true
                    text: win.asset.name || ""
                    elide: Text.ElideMiddle
                    font.pixelSize: 17
                    font.weight: Font.DemiBold
                }
            }
            Repeater {
                model: panelContent.facts
                RowLayout {
                    required property var modelData
                    width: parent.width
                    LabelText {
                        Layout.preferredWidth: parent.width * .44
                        color: win.soft
                        text: modelData[0]
                        font.pixelSize: 15
                    }
                    LabelText {
                        Layout.fillWidth: true
                        text: modelData[1]
                        font.pixelSize: 15
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }
    ScrollView {
        visible: !summary.visible && side.page !== "" && side.page !== "Files" && side.page !== "Modules"
        anchors.fill: parent
        anchors.margins: 12
        anchors.topMargin: 55
        anchors.bottomMargin: 60
        clip: true
        TextArea {
            id: result
            background: null
            font.pixelSize: 15
            padding: 8
            readOnly: true
            text: visible && !summary.visible ? win.resultText : ""
            selectByMouse: true
            wrapMode: TextEdit.Wrap
            color: win.bright
            selectionColor: win.accentColor
            selectedTextColor: win.canvasColor
            textFormat: TextEdit.PlainText
        }
    }
    Tool {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 12
        visible: side.page === "Extracted text" && !!win.resultText.trim()
        glyph: "translate"
        text: parent.width > 292 ? "Translate" : ""
        hint: "Send selected text or all text to Google Translate"
        onClicked: studio.translate(result.selectedText || win.resultText)
    }
    Row {
        visible: summary.visible
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.leftMargin: 9
        anchors.bottomMargin: 58
        Tool {
            text: "Copy path"
            glyph: "link"
            onClicked: studio.copyText(win.asset.file)
        }
        Tool {
            visible: !win.asset.remote
            text: "Show in folder"
            glyph: panelContent.width > 295 ? "reveal" : ""
            onClicked: studio.reveal()
        }
    }
    Tool {
        visible: panelContent.information && panelContent.facts.length > 0
        glyph: panelContent.details ? "prev" : "next"
        text: panelContent.details ? "Summary" : "Details"
        accent: true
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        anchors.margins: 12
        onClicked: panelContent.details = !panelContent.details
    }
    Tool {
        visible: side.page !== "Files" && side.page !== "Modules"
        glyph: "copy"
        text: !panelContent.information ? "Copy" : summary.visible ? "Copy info" : "Copy details"
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.margins: 12
        onClicked: studio.copyText(summary.visible ? win.asset.name + "\n" + panelContent.facts.map(row => row.join(": ")).join("\n") : result.selectedText || win.resultText)
    }
}
