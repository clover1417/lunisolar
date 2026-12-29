import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Lunar.Ink 1.0

Bar {
    id: shelf
    visible: win.imageReady
    floating: !win.editing
    Keys.forwardTo: [canvasKeys]
    readonly property bool narrow: width < 645
    readonly property bool spacious: width > 850
    Item {
        anchors.fill: parent
        RowLayout {
            id: viewer
            anchors.fill: parent
            anchors.leftMargin: shelf.narrow ? 14 : 25
            anchors.rightMargin: shelf.narrow ? 10 : 18
            visible: !win.editing
            spacing: shelf.narrow ? 1 : 6
            Tool {
                id: name
                readonly property string pixels: win.asset.width + " × " + win.asset.height
                readonly property string detail: (win.asset.count > 1 ? (win.asset.index + 1) + " of " + win.asset.count + "    " : "") + pixels
                Layout.minimumWidth: 91
                Layout.preferredWidth: Math.min(shelf.width * .4, (shelf.narrow ? 0 : 40) + Math.max(infoText.implicitWidth, detailWidth))
                Layout.preferredHeight: 57
                scale: 1
                hint: win.asset.name + "   ·   " + detail + "   ·   Browse files   B"
                FontMetrics {
                    id: metrics
                    font: dimensions.font
                }
                readonly property real detailWidth: metrics.advanceWidth(detail)
                onClicked: win.togglePanel("Files")
                contentItem: RowLayout {
                    spacing: 16
                    Icon {
                        visible: !shelf.narrow
                        glyph: win.asset.count > 1 ? "grid" : "folder"
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                        ink: name.hovered ? win.moonlight : win.accentColor
                    }
                    Column {
                        spacing: 3
                        Layout.fillWidth: true
                        LabelText {
                            id: infoText
                            width: parent.width
                            text: (studio.dirty ? "•  " : "") + win.asset.name
                            font.pixelSize: shelf.narrow ? 16 : 18
                            font.weight: Font.DemiBold
                            font.letterSpacing: -.5
                            elide: Text.ElideMiddle
                            color: name.fg
                        }
                        LabelText {
                            id: dimensions
                            width: parent.width
                            color: win.soft
                            font.pixelSize: 12
                            elide: Text.ElideRight
                            text: name.detailWidth <= width ? name.detail : name.pixels
                        }
                    }
                }
            }
            Tool {
                visible: win.enabledFeature("metadata")
                glyph: "info"
                hint: "File information   I"
                onClicked: studio.request("info", ["--json"])
            }
            Item {
                Layout.fillWidth: true
            }
            Tool {
                glyph: "minus"
                visible: !shelf.narrow
                hint: "Zoom out   -"
                onClicked: win.zoomCenter(.8)
            }
            Tool {
                text: Math.round(win.pixelScale * 100) + "%"
                hint: win.zoom === 1 ? "Actual size   1" : "Fit   0"
                onClicked: win.zoom === 1 ? win.actualSize() : win.resetView()
            }
            Tool {
                glyph: "add"
                visible: !shelf.narrow
                hint: "Zoom in   +"
                onClicked: win.zoomCenter(1.25)
            }
            Item {
                Layout.preferredWidth: shelf.spacious ? 32 : 7
            }
            Tool {
                glyph: "link"
                text: shelf.spacious ? "Open QR" : ""
                visible: studio.qrHost.length > 0
                hint: "Open " + studio.qrHost
                accent: true
                onClicked: studio.visitCode()
            }
            Tool {
                glyph: "edit"
                accent: !studio.dirty
                text: shelf.narrow ? "" : "Edit"
                hint: "Edit   Ctrl+E"
                visible: win.enabledFeature("annotation")
                onClicked: win.openEdit()
            }
            Tool {
                glyph: "save"
                visible: studio.dirty
                hint: "Save copy   Ctrl+S"
                accent: true
                onClicked: win.save()
            }
            Tool {
                glyph: "fullscreen"
                hint: "Fullscreen   F11"
                onClicked: win.toggleFull()
            }
            Tool {
                glyph: "more"
                hint: "Picture and file actions"
                onClicked: win.showMenu()
            }
        }
    }
}
