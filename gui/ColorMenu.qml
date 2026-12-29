import QtQuick
import QtQuick.Controls

Column {
    id: menu
    property color current: "white"
    spacing: 5
    signal changing(color c)
    signal picked(color c)

    // Hue and saturation are kept here because black, white and gray cannot carry them.
    property real hue: 0
    property real saturation: 0
    property real brightness: 1
    property real alpha: 1
    property var recent: []
    property bool pending: false
    readonly property color shown: mix(alpha)
    readonly property bool compact: width < 165 || win.height < 640
    readonly property real cell: width / 7
    readonly property int dotHeight: compact ? 21 : 26

    function editHex() {
        hex.forceActiveFocus();
        hex.selectAll();
    }
    function mix(a) {
        const c = Qt.hsva(hue, saturation, brightness, 1);
        const fit = v => Math.round(v * 255) / 255;
        return Qt.rgba(fit(c.r), fit(c.g), fit(c.b), fit(a));
    }
    function adopt(c) {
        if (Qt.colorEqual(c, shown))
            return;
        if (c.hsvHue >= 0 && c.hsvSaturation > 0)
            hue = c.hsvHue;
        if (c.hsvValue > 0)
            saturation = c.hsvSaturation;
        brightness = c.hsvValue;
        alpha = c.a;
    }
    function same(a, b) {
        return Qt.colorEqual(Qt.rgba(a.r, a.g, a.b, 1), Qt.rgba(b.r, b.g, b.b, 1));
    }
    function preview() {
        pending = true;
        changing(shown);
    }
    function settle() {
        if (!pending)
            return;
        pending = false;
        studio.keepColor(shown);
        recent = studio.recentColors();
        picked(shown);
    }
    function choose(c, whole) {
        adopt(whole ? c : Qt.rgba(c.r, c.g, c.b, alpha > 0 ? alpha : 1));
        preview();
    }
    onCurrentChanged: if (!pending)
        adopt(current)
    onVisibleChanged: if (visible)
        recent = studio.recentColors()
    Component.onCompleted: {
        adopt(current);
        recent = studio.recentColors();
    }

    component Hue: GradientStop {
        required property real phase
        position: phase
        color: Qt.hsva(phase, 1, 1, 1)
    }
    component Caption: LabelText {
        color: win.soft
        font.pixelSize: 12
        font.weight: Font.DemiBold
    }
    component Checker: Canvas {
        property int side: 5
        property real corner: 6
        onPaint: {
            const c = getContext("2d");
            c.reset();
            c.beginPath();
            c.roundedRect(0, 0, width, height, corner, corner);
            c.clip();
            c.fillStyle = win.muted;
            c.fillRect(0, 0, width, height);
            c.fillStyle = win.edge;
            for (let y = 0; y * side < height; ++y)
                for (let x = y % 2; x * side < width; x += 2)
                    c.fillRect(x * side, y * side, side, side);
        }
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
    }
    component Swatches: FocusScope {
        id: shelf
        property var colors: []
        property color marked: menu.shown
        property bool whole: false
        property int columns: 7
        property bool ring: false
        readonly property int active: colors.findIndex(c => whole ? Qt.colorEqual(c.color, marked) : menu.same(c.color, marked))
        implicitWidth: columns * menu.cell
        implicitHeight: Math.ceil(colors.length / columns) * menu.dotHeight
        activeFocusOnTab: visible
        onActiveFocusChanged: ring = activeFocus && ring
        Keys.onPressed: function (e) {
            const step = {
                [Qt.Key_Left]: -1,
                [Qt.Key_Right]: 1,
                [Qt.Key_Up]: -columns,
                [Qt.Key_Down]: columns
            }[e.key];
            if (e.key === Qt.Key_Tab || e.key === Qt.Key_Backtab)
                ring = true;
            if (!step)
                return;
            ring = true;
            const count = colors.length;
            const next = active < 0 ? 0 : (active + step + count) % count;
            if (count)
                menu.choose(colors[next].color, whole);
            e.accepted = true;
        }
        Keys.onReleased: function (e) {
            if (!e.isAutoRepeat)
                menu.settle();
        }
        Grid {
            columns: shelf.columns
            Repeater {
                model: shelf.colors
                Tool {
                    id: choice
                    required property var modelData
                    required property int index
                    implicitWidth: menu.cell
                    implicitHeight: menu.dotHeight
                    focusPolicy: Qt.NoFocus
                    selected: index === shelf.active
                    hint: modelData.name
                    onPressed: {
                        canvasKeys.forceActiveFocus();
                        shelf.ring = false;
                        menu.choose(modelData.color, shelf.whole);
                    }
                    onReleased: menu.settle()
                    onCanceled: menu.settle()
                    contentItem: Item {
                        Checker {
                            visible: choice.modelData.color.a < 1
                            anchors.fill: dot
                            corner: dot.radius
                        }
                        Rectangle {
                            id: dot
                            anchors.centerIn: parent
                            width: Math.min(menu.cell - 3, choice.selected ? 22 : 18)
                            height: width
                            radius: width / 2
                            color: choice.modelData.color
                            border.color: choice.selected && shelf.activeFocus && shelf.ring ? win.accentColor : win.translucent(win.bright, .22)
                            border.width: choice.selected && shelf.activeFocus && shelf.ring ? 2 : 1
                            Behavior on width {
                                NumberAnimation {
                                    duration: win.revealTime
                                    easing.type: Easing.OutCubic
                                }
                            }
                            Icon {
                                anchors.centerIn: parent
                                visible: choice.selected
                                glyph: "check"
                                width: 16
                                height: 16
                                weight: 2.7
                                ink: dot.color.r * .3 + dot.color.g * .59 + dot.color.b * .11 > .45 || dot.color.a < .4 ? win.canvasColor : "white"
                            }
                        }
                    }
                }
            }
        }
    }
    component Track: Slider {
        id: track
        property alias paint: ribbon.gradient
        property bool clear: false
        padding: 0
        implicitWidth: 7 * menu.cell
        implicitHeight: 24
        hoverEnabled: true
        onPressedChanged: if (!pressed)
            menu.settle()
        Keys.onReleased: function (e) {
            if (!e.isAutoRepeat)
                menu.settle();
        }
        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Item {
            Checker {
                visible: track.clear
                anchors.fill: ribbon
            }
            Rectangle {
                id: ribbon
                width: parent.width
                height: 10
                y: (parent.height - height) / 2
                radius: 6
                border.color: win.translucent(win.bright, .15)
            }
        }
        handle: Rectangle {
            width: 18
            height: 18
            radius: 9
            x: (track.width - width) * track.visualPosition
            y: (track.height - height) / 2
            color: "transparent"
            border.color: track.visualFocus ? win.accentColor : win.bright
            border.width: 3
            Rectangle {
                anchors.fill: parent
                anchors.margins: -1
                radius: width / 2
                color: "transparent"
                border.color: win.canvasShade(.4)
            }
        }
    }

    Swatches {
        colors: studio.hues
        Accessible.name: "Colors"
    }
    Item {
        id: field
        width: 7 * menu.cell
        height: menu.compact ? 70 : 98
        activeFocusOnTab: true
        Accessible.name: "Saturation and brightness"
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop {
                    position: 0
                    color: "white"
                }
                GradientStop {
                    position: 1
                    color: Qt.hsva(menu.hue, 1, 1, 1)
                }
            }
        }
        Rectangle {
            anchors.fill: parent
            border.color: field.activeFocus ? win.moonlight : "transparent"
            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: "transparent"
                }
                GradientStop {
                    position: 1
                    color: "black"
                }
            }
        }
        Rectangle {
            width: 18
            height: 18
            radius: 9
            x: Math.max(0, Math.min(parent.width - width, menu.saturation * parent.width - width / 2))
            y: Math.max(0, Math.min(parent.height - height, (1 - menu.brightness) * parent.height - height / 2))
            color: menu.mix(1)
            border.color: win.bright
            border.width: 3
            Rectangle {
                anchors.fill: parent
                anchors.margins: -1
                radius: width / 2
                color: "transparent"
                border.color: win.canvasShade(.4)
            }
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.CrossCursor
            preventStealing: true
            function take(m) {
                menu.saturation = Math.max(0, Math.min(1, m.x / width));
                menu.brightness = 1 - Math.max(0, Math.min(1, m.y / height));
                menu.preview();
            }
            onPressed: function (m) {
                field.forceActiveFocus();
                take(m);
            }
            onPositionChanged: function (m) {
                take(m);
            }
            onReleased: menu.settle()
            onCanceled: menu.settle()
        }
        Keys.onPressed: function (e) {
            const step = e.modifiers & Qt.ShiftModifier ? .1 : .01;
            const x = e.key === Qt.Key_Right ? step : e.key === Qt.Key_Left ? -step : 0;
            const y = e.key === Qt.Key_Up ? step : e.key === Qt.Key_Down ? -step : 0;
            if (!x && !y)
                return;
            menu.saturation = Math.max(0, Math.min(1, menu.saturation + x));
            menu.brightness = Math.max(0, Math.min(1, menu.brightness + y));
            menu.preview();
            e.accepted = true;
        }
        Keys.onReleased: function (e) {
            if (!e.isAutoRepeat)
                menu.settle();
        }
    }
    Track {
        Accessible.name: "Hue"
        value: menu.hue
        stepSize: 1 / 360
        onMoved: {
            menu.hue = Math.min(value, .9999);
            if (menu.saturation === 0)
                menu.saturation = 1;
            if (menu.brightness === 0)
                menu.brightness = 1;
            menu.preview();
        }
        paint: Gradient {
            orientation: Gradient.Horizontal
            Hue { phase: 0 }
            Hue { phase: 1 / 6 }
            Hue { phase: 2 / 6 }
            Hue { phase: 3 / 6 }
            Hue { phase: 4 / 6 }
            Hue { phase: 5 / 6 }
            Hue { phase: 1 }
        }
    }
    Row {
        width: menu.width
        Caption { text: "Opacity"; width: menu.width - reading.width }
        Caption { id: reading; text: Math.round(menu.alpha * 100) + "%" }
    }
    Track {
        Accessible.name: "Opacity"
        clear: true
        value: menu.alpha
        stepSize: .01
        onMoved: {
            menu.alpha = value;
            menu.preview();
        }
        paint: Gradient {
            orientation: Gradient.Horizontal
            GradientStop {
                position: 0
                color: menu.mix(0)
            }
            GradientStop {
                position: 1
                color: menu.mix(1)
            }
        }
    }
    Row {
        spacing: 5
        Caption {
            text: "Hex"
            width: 30
            anchors.verticalCenter: parent.verticalCenter
        }
        Field {
            id: hex
            width: menu.width - 65
            implicitHeight: 28
            font.pixelSize: menu.compact ? 11 : 13
            leftPadding: 6
            rightPadding: 6
            maximumLength: 64
            Accessible.name: "Hex color"
            background: Item {
                Rectangle {
                    width: parent.width
                    anchors.bottom: parent.bottom
                    height: hex.activeFocus ? 2 : 1
                    color: hex.wrong ? hex.color : hex.activeFocus ? win.moonlight : win.edge
                    Behavior on color {
                        ColorAnimation { duration: win.responseTime }
                    }
                }
            }
            property bool wrong: false
            property bool edited: false
            readonly property string written: studio.colorText(Qt.rgba(menu.shown.r, menu.shown.g, menu.shown.b, 1))
            onWrittenChanged: if (!edited)
                text = written
            Component.onCompleted: text = written
            color: wrong ? win.destructiveColor : win.bright
            function read(finished) {
                const c = studio.parseColor(text);
                wrong = finished && c === undefined;
                if (c === undefined)
                    return;
                const hexRGB = /^(#|0x)?([0-9a-f]{3}|[0-9a-f]{6})$/i.test(text.trim());
                const parsed = hexRGB ? Qt.rgba(c.r, c.g, c.b, menu.alpha) : c;
                const own = finished || /^#?([0-9a-f]{6}|[0-9a-f]{8})$/i.test(text.trim()) || text.length > 9;
                if (own && !Qt.colorEqual(parsed, menu.shown)) {
                    menu.adopt(parsed);
                    menu.preview();
                }
            }
            function finish() {
                if (!edited)
                    return;
                read(true);
                if (wrong)
                    return;
                menu.settle();
                edited = false;
                text = written;
            }
            onTextEdited: {
                edited = true;
                read(false);
            }
            onAccepted: {
                finish();
                if (!wrong)
                    canvasKeys.forceActiveFocus();
            }
            Keys.onShortcutOverride: e => {
                if (e.key === Qt.Key_Escape)
                    e.accepted = true;
            }
            Keys.onEscapePressed: {
                edited = wrong = false;
                menu.settle();
                text = written;
                canvasKeys.forceActiveFocus();
            }
            onActiveFocusChanged: if (activeFocus)
                selectAll();
            else {
                finish();
                wrong = edited = false;
                text = written;
            }
        }
        Item {
            width: 25
            height: 24
            anchors.verticalCenter: parent.verticalCenter
            Checker { anchors.fill: parent; corner: 0 }
            Rectangle {
                anchors.fill: parent
                color: menu.shown
            }
        }
    }
    Row {
        visible: menu.recent.length > 0
        Caption {
            text: "Recent"
            width: menu.cell * 2
            anchors.verticalCenter: parent.verticalCenter
        }
        Swatches {
            columns: 5
            colors: menu.recent.slice(0, 5)
            whole: true
            Accessible.name: "Recent colors"
        }
    }
}
