import QtQuick

Row {
    id: actions
    property bool labels: true
    readonly property bool condensed: compact && !!win.player
    readonly property bool failure: !!studio.searchError
    readonly property string provider: win.cfg.search_provider || "Google Lens"
    property bool compact: false
    property bool includeText: true
    property int slot: compact ? 40 : 44
    spacing: labels && !compact ? 6 : 0

    component Action: Tool {
        implicitWidth: text ? labelWidth + (actions.compact ? 12 : 24) : actions.slot
        size: actions.compact ? win.glyphSize - 2 : win.glyphSize
        labelSize: actions.compact ? win.captionSize : win.labelSize
        enabled: !studio.busy || studio.searching
    }
    Action {
        glyph: "copy"
        text: actions.labels ? "Copy" : ""
        hint: (win.player ? "Copy frame" : "Copy image") + "   Ctrl+C"
        onClicked: win.pickingText ? reader.copy() : win.copyPixels()
    }
    Action {
        id: search
        visible: win.canSearch
        enabled: !studio.busy && !studio.searching
        readonly property bool caption: actions.labels && !actions.condensed
        implicitWidth: caption ? (actions.compact ? 85 : 103) : actions.slot
        glyph: actions.failure ? "rotate" : "search"
        text: !caption ? "" : actions.failure ? "Retry" : "Search"
        hint: actions.failure ? studio.searchError + " Retry " + actions.provider : (win.player ? "Send this frame to " : "Send this image to ") + actions.provider
        selected: studio.searching || actions.failure
        disabledOpacity: studio.searching ? 1 : .56
        onClicked: actions.failure ? studio.retrySearch() : win.visualSearch()
        Rectangle {
            id: progress
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 2
            anchors.horizontalCenter: parent.horizontalCenter
            height: 2
            width: parent.width * .65
            color: actions.failure ? win.destructiveColor : win.accentColor
            visible: actions.failure || !!studio.searching
            SequentialAnimation on opacity {
                running: win.motion && !!studio.searching
                loops: Animation.Infinite
                NumberAnimation { from: 1; to: .35; duration: 450 }
                NumberAnimation { from: .35; to: 1; duration: 450 }
                onStopped: progress.opacity = 1
            }
        }
    }
    Action {
        visible: actions.includeText && win.enabledFeature("text")
        glyph: "ocr"
        text: actions.labels ? "Extract text" : ""
        hint: "Extract text   Ctrl+T"
        selected: win.pickingText
        onClicked: win.textScan()
        Timer {
            interval: 120
            running: parent.hovered && win.imageReady && !win.pickingText && (win.cfg.providers || []).indexOf("ocr") < 0
            onTriggered: studio.readText()
        }
    }
}
