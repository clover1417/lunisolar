import QtQuick

Item {
    id: audio
    readonly property string title: (win.player && win.player.title || win.asset.name).replace(/\.[a-zA-Z0-9]{2,5}$/, "")
    readonly property bool shortView: height < 320
    Column {
        width: parent.width * .86
        anchors.left: parent.left
        anchors.leftMargin: Math.round(parent.width * .07)
        anchors.verticalCenter: parent.verticalCenter
        spacing: audio.shortView ? 12 : 19
        Row {
            spacing: 14
            Icon {
                glyph: "music"
                ink: win.accentColor
                width: 21
                height: 21
            }
            LabelText {
                font.weight: Font.DemiBold
                text: win.asset.format + (win.asset.count > 1 ? "    /    " + String(win.asset.index + 1).padStart(2, "0") + " of " + win.asset.count : "")
                color: win.soft
                font.letterSpacing: 1.15
            }
        }
        LabelText {
            text: audio.title
            width: parent.width
            maximumLineCount: audio.shortView ? 1 : 2
            wrapMode: Text.Wrap
            elide: Text.ElideRight
            font.weight: Font.DemiBold
            font.pixelSize: Math.min(78, Math.max(28, Math.min(width * .059, audio.height * .145)))
            font.letterSpacing: audio.shortView ? -.9 : -1.7
        }
    }
}
