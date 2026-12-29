import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: shell
    readonly property int headerHeight: win.compact ? 46 : 54
    readonly property int railWidth: win.compact ? 44 : win.width < 900 ? 54 : 64
    readonly property int inspectorWidth: Math.min(230, Math.max(164, Math.round(width * .24)), Math.round(width * .4))
    readonly property bool selected: win.hasSelection || labelInput.visible
    readonly property string activeTool: selected ? win.brush.tool || "multiple" : win.tool === "picker" ? win.samplerTool : win.tool
    readonly property bool hasOptions: activeTool !== "ocr"
    readonly property int dockWidth: railWidth + (hasOptions && !collapsed ? inspectorWidth : 0)
    readonly property bool roomForSize: height - headerHeight >= 11 * 26 + 76
    readonly property int stepHeight: Math.max(26, Math.min(48, Math.floor((height - headerHeight - (roomForSize ? 76 : 12)) / 11)))
    readonly property var shapes: ["rect", "ellipse", "triangle", "diamond"]
    readonly property var covers: ["blur", "pixelate", "redact"]
    readonly property var lines: ["line", "arrow"]
    property bool collapsed: width < 780 && ["pen", "highlight", "eraser", "select"].includes(activeTool)
    property bool samplingFill: false

    function pickColor() {
        collapsed = false;
        inspector.editHex();
    }
    function sample() {
        samplingFill = inspector.editingFill;
        win.chooseTool("picker");
    }

    onActiveToolChanged: {
        if (win.tool !== "picker")
            samplingFill = false;
        if (hasOptions && !selected && win.tool !== "picker" &&
                !["select", "pen", "eraser", "highlight", "text"].includes(activeTool))
            collapsed = false;
    }

    Rectangle {
        id: header
        anchors.left: parent.left
        anchors.right: parent.right
        height: shell.headerHeight
        color: win.headerColor
        Row {
            id: history
            readonly property bool labels: commands.x - shell.railWidth > 212
            x: win.compact ? 4 : 8
            anchors.verticalCenter: parent.verticalCenter
            Tool {
                implicitWidth: shell.railWidth - x
                glyph: "return"
                hint: "Back to viewer   Ctrl+E"
                onClicked: {
                    if (reader.active)
                        reader.leave();
                    win.openEdit();
                }
            }
            Tool {
                implicitWidth: win.compact ? 34 : 46
                glyph: "undo"
                text: history.labels ? "Undo" : ""
                width: text ? labelWidth + 22 : implicitWidth
                hint: "Undo   Ctrl+Z"
                enabled: studio.canUndo
                onClicked: studio.undo()
            }
            Tool {
                implicitWidth: win.compact ? 34 : 46
                glyph: "redo"
                text: history.labels ? "Redo" : ""
                width: text ? labelWidth + 22 : implicitWidth
                hint: "Redo   Ctrl+Shift+Z"
                enabled: studio.canRedo
                onClicked: studio.redo()
            }
        }
        Row {
            x: Math.min((parent.width - width) / 2, commands.x - width - 24)
            anchors.verticalCenter: parent.verticalCenter
            visible: x > history.x + history.width + 24
            LabelText {
                anchors.verticalCenter: parent.verticalCenter
                text: win.asset.width + " × " + win.asset.height
                color: win.soft
                font.pixelSize: 14
                font.weight: Font.Normal
            }
            Tool {
                implicitWidth: 66
                text: Math.round(win.pixelScale * 100) + "%"
                labelSize: 14
                hint: win.zoom === 1 ? "Actual size   1" : "Fit to window   0"
                onClicked: win.zoom === 1 ? win.actualSize() : win.resetView()
            }
        }
        Row {
            id: commands
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: win.compact ? 5 : 12
            spacing: win.compact ? 3 : 12
            PixelActions {
                compact: win.compact
                labels: win.width >= 580
            }
            Tool {
                glyph: "save"
                text: "Save copy"
                accent: true
                implicitWidth: labelWidth + (win.compact ? 19 : 24)
                hint: "Save a copy   Ctrl+S"
                labelSize: win.compact ? win.captionSize : win.labelSize
                enabled: !studio.busy
                onClicked: win.save()
            }
        }
    }
    Rectangle {
        id: rail
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        width: shell.railWidth
        color: win.headerColor
        Column {
            y: Math.max(0, Math.min(12, (parent.height - 11 * shell.stepHeight - 12 - (shell.roomForSize ? 56 : 0)) / 2))
            Repeater {
                model: [
                    ["crop", "crop", "Crop and rotate   C"],
                    ["adjust", "adjust", "Adjust light and color   J"],
                    ["filters", "filters", "Photo filters   F"],
                    ["select", "select", "Select and move   V"],
                    ["pen", "pen", "Pen   P"],
                    ["eraser", "eraser", "Eraser   E"],
                    ["highlight", "highlight", "Highlighter   H"],
                    ["lines", "arrow", "Line and arrow   A"],
                    ["shapes", "shapes", "Shapes   S"],
                    ["text", "text", "Add text   T"],
                    ["covers", "blur", "Blur, pixelate or black out   U"]
                ]
                Tool {
                    id: action
                    opacity: 1
                    required property var modelData
                    readonly property string actionId: modelData[0]
                    implicitWidth: rail.width
                    implicitHeight: shell.stepHeight + (actionId === "filters" ? 12 : 0)
                    bottomPadding: actionId === "filters" ? 12 : 0
                    size: win.compact ? 19 : 23
                    glyph: selected && ["covers", "lines", "shapes"].includes(actionId) ? shell.activeTool : modelData[1]
                    hint: modelData[2]
                    hintBeside: true
                    selected: shell.activeTool === actionId || (shell[actionId] || []).includes(shell.activeTool)
                    fg: selected ? win.accentColor : hovered || visualFocus ? win.moonlight : win.bright
                    Rectangle {
                        width: 3
                        y: (shell.stepHeight - height) / 2
                        height: Math.round(shell.stepHeight * .72)
                        color: win.accentColor
                        opacity: action.selected ? 1 : 0
                        Behavior on opacity {
                            NumberAnimation { duration: win.responseTime }
                        }
                    }
                    Icon {
                        visible: action.selected && shell.hasOptions && !shell.selected && !brushSize.visible
                        width: 12
                        height: width
                        x: parent.width - width
                        y: (shell.stepHeight - height) / 2
                        glyph: shell.collapsed ? "next" : "prev"
                        ink: action.fg
                    }
                    onClicked: {
                        if (selected && shell.hasOptions && !shell.selected)
                            shell.collapsed = !shell.collapsed;
                        else {
                            if (actionId !== "select")
                                shell.collapsed = false;
                            win.chooseTool(vectors.latest(actionId));
                        }
                    }
                    Rectangle {
                        visible: action.actionId === "filters"
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: parent.height - 6
                        width: parent.width * .5
                        height: 1
                        color: win.edge
                    }
                }
            }
            Tool {
                id: brushSize
                visible: shell.roomForSize && (inspector.stroke || shell.activeTool === "text")
                implicitWidth: rail.width
                implicitHeight: 56
                hint: (shell.collapsed ? "Show" : "Hide") + " brush settings   [  ]  Brush size"
                hintBeside: true
                onClicked: shell.collapsed = !shell.collapsed
                contentItem: Item {
                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 8
                        width: 20
                        height: 20
                        radius: 10
                        color: inspector.withColor ? win.ink : shell.activeTool === "redact" ? "black" : win.soft
                        border.color: win.translucent(win.bright, .44)
                    }
                    Icon {
                        x: parent.width - width - 1
                        y: 11
                        width: 14
                        height: 14
                        glyph: shell.collapsed ? "next" : "prev"
                        ink: brushSize.fg
                    }
                    LabelText {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 32
                        text: win.strokeSize + " px"
                        color: brushSize.fg
                        font.pixelSize: win.compact ? 11 : 13
                    }
                }
            }
        }
    }
    Inspector {
        id: inspector
        anchors.top: header.bottom
        anchors.left: rail.right
        anchors.bottom: parent.bottom
        width: shell.inspectorWidth
        visible: shell.hasOptions && !shell.collapsed
    }
}
