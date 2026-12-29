import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: pane
    color: win.panelColor
    readonly property string tool: shell.activeTool
    readonly property bool shape: shell.shapes.includes(tool)
    readonly property bool cover: shell.covers.includes(tool)
    readonly property bool line: shell.lines.includes(tool)
    readonly property bool photo: tool === "adjust" || tool === "filters"
    readonly property bool styling: !photo && tool !== "crop" && tool !== "select" && tool !== "ocr"
    readonly property bool withColor: styling && !!win.brush.inked
    readonly property bool stroke: styling && !!win.brush.sized && tool !== "text" && tool !== "multiple"
    readonly property bool narrow: width < 195
    readonly property int inset: narrow ? 10 : 16
    readonly property int unit: narrow || height < 570 ? 32 : 38
    readonly property int span: width - inset * 2
    readonly property string title: ({
        rect: "Rectangle", ellipse: "Ellipse", triangle: "Triangle", diamond: "Diamond",
        arrow: "Arrow", line: "Line", blur: "Blur", pixelate: "Pixelate", redact: "Black out",
        select: "Select", pen: "Pen", highlight: "Highlighter", text: "Text", eraser: "Eraser",
        crop: "Crop", adjust: "Adjust photo", filters: "Photo filters", multiple: win.brush.count + " marks"
    })[tool] || ""
    property bool fillTarget: false
    readonly property bool editingFill: fillTarget && shape && !!win.brush.filled
    readonly property var tones: win.tones

    function editHex() {
        if (withColor) {
            settings.contentY = Math.max(0, Math.min(settings.contentHeight - settings.height, colors.y - 8));
            colors.editHex();
        }
    }

    component Option: Tool {
        id: option
        implicitHeight: pane.unit
        implicitWidth: Math.floor(pane.span / 4)
        size: pane.narrow ? 18 : 21
        scale: down ? .95 : hovered ? 1.04 : 1
        labelSize: pane.narrow ? 12 : 14
        fg: hovered || visualFocus ? win.moonlight : selected ? win.accentColor : win.bright
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            height: option.text ? 2 : 4
            width: option.text ? Math.min(parent.width * .62, option.labelWidth) : height
            radius: option.text ? 0 : height / 2
            color: win.accentColor
            opacity: option.selected ? 1 : 0
            Behavior on opacity {
                NumberAnimation { duration: win.responseTime }
            }
        }
    }
    component Caption: LabelText {
        color: win.soft
        font.pixelSize: pane.narrow ? 12 : 13
        font.weight: Font.Normal
    }
    component Dial: Column {
        id: dial
        required property string title
        property real number: 0
        property int low: 0
        property int high: 100
        property int zero: low
        property string suffix: ""
        signal adjust(int value)
        signal done
        width: pane.span
        RowLayout {
            width: parent.width
            LabelText {
                text: dial.title
                font.pixelSize: pane.narrow ? 12 : 14
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            Caption { text: Math.round(dial.number) + dial.suffix }
        }
        Rail {
            width: parent.width
            implicitHeight: 20
            from: dial.low
            to: dial.high
            zero: dial.zero
            value: dial.number
            stepSize: 1
            tint: win.accentColor
            Accessible.name: dial.title
            onMoved: {
                dial.adjust(Math.round(value));
                if (!pressed)
                    dial.done();
            }
            onPressedChanged: if (!pressed)
                dial.done()
        }
    }
    component Choices: Row {
        id: list
        required property var choices
        required property string current
        property int iconSize: pane.narrow ? 18 : 21
        signal choose(string key)
        Repeater {
            model: list.choices
            Option {
                required property var modelData
                size: list.iconSize
                implicitWidth: Math.floor(pane.span / list.choices.length)
                glyph: modelData[1]
                hint: modelData[2]
                selected: list.current === modelData[0]
                onClicked: list.choose(modelData[0])
            }
        }
    }
    component Words: Item {
        id: words
        required property var choices
        required property string current
        signal choose(string key)
        width: pane.span
        height: pane.unit
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            readonly property real natural: {
                let sum = 0;
                for (let i = 0; i < children.length; ++i)
                    sum += children[i].labelWidth || 0;
                return sum;
            }
            readonly property real gap: Math.max(6, (pane.span - natural) / words.choices.length)
            id: row
            Repeater {
                model: words.choices
                Option {
                    required property var modelData
                    implicitWidth: labelWidth + row.gap
                    text: modelData[1]
                    hint: modelData[2] || ""
                    selected: words.current === modelData[0]
                    onClicked: words.choose(modelData[0])
                }
            }
        }
    }
    component Setting: Option {
        implicitWidth: pane.span
        contentItem: Row {
            spacing: 10
            Icon {
                width: 19
                height: 19
                anchors.verticalCenter: parent.verticalCenter
                glyph: parent.parent.glyph
                ink: parent.parent.fg
            }
            LabelText {
                text: parent.parent.text
                color: parent.parent.fg
                font.pixelSize: pane.narrow ? 13 : 14
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }

    onToolChanged: {
        settings.contentY = 0;
        if (win.motion && visible)
            reveal.restart();
        if (!shape)
            fillTarget = false;
    }
    NumberAnimation {
        id: reveal
        target: fields
        property: "opacity"
        from: .45
        to: 1
        duration: 120
        easing.type: Easing.OutCubic
    }
    Flickable {
        id: settings
        anchors.fill: parent
        anchors.bottomMargin: commit.visible ? commit.height + 14 : 0
        contentHeight: fields.height + (commit.visible ? 4 : 12)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {
            policy: size < 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            hoverEnabled: true
            palette.mid: hovered ? win.soft : win.edge
            palette.dark: win.accentColor
        }
        Connections {
            target: win
            function onActiveFocusItemChanged() {
                const item = win.activeFocusItem;
                let ancestor = item;
                while (ancestor && ancestor !== fields)
                    ancestor = ancestor.parent;
                if (!ancestor)
                    return;
                const top = item.mapToItem(fields, 0, 0).y;
                const bottom = top + item.height;
                if (top < settings.contentY)
                    settings.contentY = Math.max(0, top - 8);
                else if (bottom > settings.contentY + settings.height)
                    settings.contentY = Math.min(settings.contentHeight, bottom + 8) - settings.height;
            }
        }

        Column {
            id: fields
            x: pane.inset
            width: pane.span
            readonly property bool tight: pane.stroke && pane.height < 340
            spacing: tight ? 4 : pane.stroke ? 8 : pane.unit === 32 ? 6 : 10
            topPadding: tight ? 5 : pane.stroke ? 10 : pane.unit === 32 ? 9 : 14
            Row {
                width: pane.span
                height: fields.tight ? 24 : pane.stroke ? 26 : 30
                LabelText {
                    text: pane.title
                    font.pixelSize: pane.narrow ? 16 : 18
                    font.weight: Font.Medium
                    width: pane.span - icons.width
                    elide: Text.ElideRight
                    anchors.verticalCenter: parent.verticalCenter
                }
                Row {
                    id: icons
                    anchors.verticalCenter: parent.verticalCenter
                    Caption {
                        visible: pane.stroke
                        text: win.strokeSize + " px"
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Option {
                        visible: pane.tool === "adjust"
                        implicitWidth: 32
                        implicitHeight: 30
                        size: 19
                        glyph: "auto"
                        hint: "Adjust automatically"
                        onClicked: studio.setGrade(studio.suggestedGrade())
                    }
                    Option {
                        visible: pane.photo
                        enabled: !studio.uniforms(pane.tones).neutral
                        implicitWidth: 32
                        implicitHeight: 30
                        size: 19
                        glyph: "compare"
                        hint: "Hold to see the original"
                        selected: win.showOriginal
                        onDownChanged: win.showOriginal = down
                    }
                    Option {
                        visible: pane.withColor && win.enabledFeature("color")
                        implicitWidth: 32
                        implicitHeight: 30
                        size: 19
                        glyph: "picker"
                        hint: "Pick a color from the picture   I"
                        selected: win.tool === "picker"
                        onClicked: selected ? win.chooseTool(win.samplerTool) : shell.sample()
                    }
                }
            }

            Column {
                visible: pane.tool === "select"
                Setting {
                    text: "Select all"
                    glyph: "select"
                    hint: "Ctrl+A"
                    enabled: vectors.total > 0
                    onClicked: vectors.key(Qt.Key_A, Qt.ControlModifier)
                }
                Setting {
                    text: "Clear all"
                    glyph: "trash"
                    enabled: vectors.total > 0
                    onClicked: vectors.clear()
                }
                Setting {
                    text: "Fit to window"
                    glyph: "fullscreen"
                    hint: "0"
                    enabled: win.zoom !== 1
                    onClicked: win.resetView()
                }
                Setting {
                    text: "Actual size"
                    glyph: "fit"
                    hint: "1"
                    enabled: Math.abs(win.pixelScale - 1) > .001
                    onClicked: win.actualSize()
                }
            }

            Repeater {
                model: pane.tool !== "adjust" ? [] : [
                    ["Light", [["exposure", "Exposure"], ["contrast", "Contrast"], ["highlights", "Highlights"], ["shadows", "Shadows"], ["vignette", "Vignette", 0]]],
                    ["Color", [["saturation", "Saturation"], ["warmth", "Warmth"], ["tint", "Tint"]]],
                    ["Detail", [["sharpness", "Sharpness", 0]]]
                ]
                Column {
                    id: group
                    required property var modelData
                    spacing: 5
                    Caption { text: group.modelData[0] }
                    Repeater {
                        model: group.modelData[1]
                        Dial {
                            required property var modelData
                            title: modelData[1]
                            number: pane.tones[modelData[0]]
                            low: modelData[2] === undefined ? -100 : 0
                            zero: 0
                            onAdjust: n => win.previewTone(modelData[0], n)
                            onDone: win.settleTone()
                        }
                    }
                }
            }
            Dial {
                visible: pane.tool === "filters"
                enabled: !!pane.tones.filter
                opacity: enabled ? 1 : .5
                title: "Intensity"
                suffix: "%"
                number: pane.tones.intensity
                onAdjust: n => win.previewTone("intensity", n)
                onDone: win.settleTone()
            }
            Grid {
                id: presets
                visible: pane.tool === "filters"
                columns: 2
                spacing: 8
                readonly property int cell: Math.floor((pane.span - spacing) / 2)
                Repeater {
                    model: presets.visible ? [""].concat(studio.filters) : []
                    AbstractButton {
                        id: preset
                        required property string modelData
                        readonly property bool selected: pane.tones.filter === modelData
                        width: presets.cell
                        height: Math.round(width * (pane.height < 340 ? .57 : .62)) + 21
                        text: modelData ? modelData[0].toUpperCase() + modelData.slice(1) : "Original"
                        focusPolicy: Qt.TabFocus
                        hoverEnabled: true
                        scale: down ? .97 : 1
                        Behavior on scale {
                            NumberAnimation { duration: win.responseTime; easing.type: Easing.OutCubic }
                        }
                        onClicked: {
                            win.previewTone("filter", modelData);
                            win.settleTone();
                        }
                        HoverHandler {
                            cursorShape: Qt.PointingHandCursor
                        }
                        background: null
                        contentItem: Item {
                            Photo {
                                width: parent.width
                                height: parent.height - 21
                                source: thumbnail
                                extent: Qt.size(240, 160)
                                tones: studio.uniforms(Object.assign({}, pane.tones, {
                                    filter: preset.modelData,
                                    intensity: 100
                                }))
                            }
                            Rectangle {
                                y: parent.height - 21
                                height: 2
                                width: parent.width
                                color: preset.visualFocus || preset.hovered ? win.moonlight : win.accentColor
                                opacity: preset.selected || preset.visualFocus || preset.hovered ? 1 : 0
                                Behavior on opacity {
                                    NumberAnimation { duration: win.responseTime }
                                }
                            }
                            LabelText {
                                anchors.bottom: parent.bottom
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: preset.text
                                font.pixelSize: 12
                                color: preset.hovered || preset.visualFocus ? win.moonlight : preset.selected ? win.accentColor : win.bright
                            }
                        }
                    }
                }
                Image {
                    id: thumbnail
                    visible: false
                    source: presets.visible ? "image://media/small" + studio.raster : ""
                    cache: false
                }
            }
            Setting {
                visible: pane.tool === "adjust" && win.adjusted
                text: "Reset"
                glyph: "undo"
                onClicked: win.resetTones()
            }

            Column {
                visible: pane.tool === "crop"
                spacing: 6
                Row {
                    Repeater {
                        model: [["left", "Rotate left"], ["rotate", "Rotate right"], ["flip", "Flip sideways"], ["flop", "Flip upside down"]]
                        Option {
                            required property var modelData
                            glyph: modelData[0]
                            hint: modelData[1]
                            onClicked: win.single(modelData[0])
                        }
                    }
                }
                Dial {
                    title: "Straighten"
                    number: crop.tilt
                    low: -45
                    high: 45
                    zero: 0
                    suffix: "°"
                    onAdjust: n => crop.tilt = n
                }
                Caption { text: "Shape" }
                Grid {
                    columns: 2
                    Repeater {
                        model: [["free", "Free"], ["original", "Original"], ["1:1", "Square"], ["4:3", "4:3"], ["3:2", "3:2"], ["16:9", "16:9"]]
                        Option {
                            required property var modelData
                            implicitWidth: Math.floor(pane.span / 2)
                            implicitHeight: pane.unit - 4
                            text: crop.upright && modelData[0].includes(":") ? modelData[1].split(":").reverse().join(":") : modelData[1]
                            selected: crop.shape === modelData[0]
                            onClicked: crop.choose(modelData[0])
                        }
                    }
                }
                Setting {
                    text: crop.upright ? "Landscape" : "Portrait"
                    glyph: "swap"
                    enabled: crop.turnable
                    onClicked: crop.turn()
                }
                Setting {
                    text: "Resize"
                    glyph: "fit"
                    onClicked: {
                        crop.apply();
                        win.chooseSize();
                    }
                }
            }

            Thickness {
                visible: pane.stroke
                width: pane.span
                value: win.strokeSize
                from: win.brush.minimum || 1
                to: win.brush.maximum || 24
                onMoved: n => win.setStrokeSize(n)
                onSettled: vectors.settle()
            }
            Choices {
                visible: pane.shape
                current: pane.tool
                choices: [["rect", "rect", "Rectangle   R"], ["ellipse", "ellipse", "Ellipse   O"], ["triangle", "triangle", "Triangle"], ["diamond", "diamond", "Diamond"]]
                onChoose: key => vectors.setVariant(key)
            }
            Choices {
                visible: pane.cover
                current: pane.tool
                choices: [["blur", "blur", "Blur   U"], ["pixelate", "pixelate", "Pixelate   X"], ["redact", "redact", "Black out   D"]]
                onChoose: key => vectors.setVariant(key)
            }
            Words {
                visible: pane.tool === "eraser"
                current: win.brush.whole ? "object" : "pixel"
                choices: [["pixel", "Pixel", "Rub out a part"], ["object", "Object", "Remove the whole mark"]]
                onChoose: key => vectors.setWhole(key === "object")
            }
            Choices {
                visible: pane.line
                current: win.brush.heads || "none"
                choices: [["none", "line", "Line   L"], ["start", "start", "Arrow at the start"], ["end", "arrow", "Arrow at the end   A"], ["both", "both", "Arrows at both ends"]]
                onChoose: key => vectors.setHeads(key)
            }
            Choices {
                visible: pane.shape || pane.line
                iconSize: 32
                current: win.brush.dash || "solid"
                choices: [["solid", "solid", "Solid"], ["dash", "dash", "Dashed"], ["dot", "dot", "Dotted"]]
                onChoose: key => vectors.setDash(key)
            }
            Setting {
                visible: pane.line && !!win.brush.cornered
                text: win.brush.sharp ? "Curved bend" : "Sharp bend"
                glyph: win.brush.sharp ? "round" : "sharp"
                onClicked: vectors.setSharp(!win.brush.sharp)
            }
            Dial {
                visible: pane.tool === "rect"
                title: "Corners"
                suffix: "%"
                number: win.brush.sharp ? 0 : win.brush.rounding || 0
                onAdjust: n => vectors.setRounding(n)
                onDone: vectors.settle()
            }
            Dial {
                visible: !!win.brush.strong && pane.styling
                title: "Strength"
                suffix: "%"
                low: 1
                number: win.brush.strength || 1
                onAdjust: n => vectors.setStrength(n)
                onDone: vectors.settle()
            }
            Dial {
                visible: pane.tool === "text"
                title: "Size"
                suffix: " px"
                number: win.strokeSize
                low: win.brush.minimum || 1
                high: win.brush.maximum || 24
                onAdjust: n => win.setStrokeSize(n)
                onDone: vectors.settle()
            }
            Setting {
                visible: pane.tool === "eraser"
                text: "Clear all"
                glyph: "trash"
                enabled: vectors.total > 0
                onClicked: vectors.clear()
            }
            Row {
                visible: pane.shape
                Option {
                    text: "Stroke"
                    implicitWidth: Math.floor((pane.span - 34) / 2)
                    selected: !pane.editingFill
                    onClicked: pane.fillTarget = false
                }
                Option {
                    text: "Fill"
                    implicitWidth: Math.floor((pane.span - 34) / 2)
                    selected: pane.editingFill
                    onClicked: {
                        pane.fillTarget = true;
                        if (!win.brush.filled)
                            vectors.setFilled(true);
                    }
                }
                Option {
                    glyph: "nofill"
                    hint: "No fill"
                    implicitWidth: 34
                    size: 17
                    enabled: !!win.brush.filled
                    onClicked: {
                        vectors.setFilled(false);
                        pane.fillTarget = false;
                    }
                }
            }
            ColorMenu {
                id: colors
                width: pane.span
                visible: pane.withColor
                current: pane.editingFill ? win.brush.fill || win.ink : win.ink
                onChanging: c => {
                    if (pane.editingFill)
                        vectors.setFill(c);
                    else
                        vectors.setInk(c);
                }
                onPicked: vectors.settle()
            }
            Row {
                visible: win.hasSelection && pane.styling
                Option {
                    glyph: "behind"
                    hint: "Send to back   Ctrl+Shift+["
                    onClicked: win.arrange(false)
                }
                Option {
                    glyph: "front"
                    hint: "Bring to front   Ctrl+Shift+]"
                    onClicked: win.arrange(true)
                }
                Option {
                    glyph: "duplicate"
                    hint: "Duplicate   Ctrl+D"
                    onClicked: win.duplicateMark()
                }
                Option {
                    glyph: "trash"
                    hint: "Remove   Delete"
                    onClicked: win.removeMark()
                }
            }
        }
    }
    Tool {
        id: commit
        visible: pane.tool === "crop"
        x: pane.inset
        y: Math.min(fields.height, settings.height) + 6
        implicitWidth: pane.span
        implicitHeight: 38
        text: "Crop"
        glyph: "crop"
        hint: "Apply crop   Enter"
        enabled: crop.changed
        scale: down ? .98 : 1
        fg: enabled ? win.canvasColor : win.bright
        onClicked: crop.apply()
        background: Rectangle {
            visible: commit.enabled
            color: commit.hovered || commit.visualFocus ? win.moonlight : win.accentColor
            Behavior on color {
                ColorAnimation { duration: win.responseTime }
            }
        }
    }
}
