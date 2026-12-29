import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import Lunar.Ink 1.0

Item {
    id: picker
    property bool active: false
    property point corner
    property real scaling: 1
    property string frameFile
    readonly property var words: studio.words
    readonly property bool panning: hand.panning
    readonly property real ratio: frameFile ? still.fit * still.zoom : scaling
    readonly property real imageLeft: frameFile ? (width - still.implicitWidth * ratio) / 2 + still.panX : corner.x
    readonly property real imageTop: frameFile ? (height - still.implicitHeight * ratio) / 2 + still.panY : corner.y
    readonly property real reach: 5 / ratio
    property string former: "pen"
    readonly property int barHeight: win.compact ? 46 : 54
    readonly property bool ready: words.ready
    readonly property var targets: active ? words.links : []
    property real savedZoom
    property real savedX
    property real savedY
    property Item savedFocus
    property bool savedCollapsed
    property point focusedLink: Qt.point(-1e6, -1e6)
    readonly property point noLink: Qt.point(-1e6, -1e6)
    clip: true
    visible: active || opacity > 0
    enabled: active
    opacity: active ? 1 : 0
    Behavior on opacity {
        NumberAnimation {
            duration: win.responseTime
            easing.type: Easing.OutCubic
        }
    }

    function start(file) {
        savedZoom = win.zoom;
        savedX = win.panX;
        savedY = win.panY;
        savedFocus = win.activeFocusItem;
        const before = win.fitRatio * win.zoom;
        const center = mapToItem(win.contentItem, width / 2, height / 2);
        if (win.editing && win.imageReady) {
            former = win.tool;
            savedCollapsed = !!editor.item && editor.item.collapsed;
            win.chooseTool("ocr");
        }
        win.hiddenControls = false;
        focusedLink = noLink;
        hand.clicks = 0;
        words.clear();
        studio.releaseFrame(frameFile);
        frameFile = file || "";
        still.reset();
        studio.readText(frameFile);
        active = true;
        if (!frameFile && savedZoom !== 1) {
            const samePoint = mapFromItem(win.contentItem, center.x, center.y);
            win.zoom = before / win.fitRatio;
            win.panX = savedX + samePoint.x - width / 2;
            win.panY = savedY + samePoint.y - height / 2;
            win.clampPan();
        }
        canvasKeys.forceActiveFocus();
    }
    function leave() {
        if (!active)
            return;
        active = false;
        if (win.tool === "ocr") {
            win.chooseTool(former);
            if (editor.item)
                editor.item.collapsed = savedCollapsed;
        }
        words.clear();
        const file = frameFile;
        frameFile = "";
        studio.releaseFrame(file);
        if (file || words.reading)
            words.forget();
        win.zoom = savedZoom;
        win.panX = savedX;
        win.panY = savedY;
        win.spaceHeld = false;
        (savedFocus && savedFocus.enabled && savedFocus.visible ? savedFocus : canvasKeys).forceActiveFocus();
    }
    function copy() {
        if (ready)
            words.copy();
    }
    function describe(item) {
        return item.url ? "Open " + item.url : "Copy QR text: " + item.label;
    }
    function spot(x, y) {
        return Qt.point((x - imageLeft) / ratio, (y - imageTop) / ratio);
    }
    function zoomAt(x, y, factor) {
        if (frameFile)
            still.zoomAt(x, y, factor);
        else
            win.zoomAt(x, y, factor);
    }
    function panBy(x, y) {
        if (frameFile) {
            still.panX += x;
            still.panY += y;
            still.clamp();
        } else {
            win.panX += x;
            win.panY += y;
            win.clampPan();
        }
    }
    function key(e) {
        const far = e.modifiers & Qt.ShiftModifier;
        if (frameFile && [Qt.Key_Space, Qt.Key_Period, Qt.Key_Comma].includes(e.key)) {
            leave();
            return false;
        }
        if (e.key === Qt.Key_Left || e.key === Qt.Key_Right) {
            if (far)
                words.step(e.key === Qt.Key_Left ? -1 : 1, 0);
            else
                panBy(e.key === Qt.Key_Left ? 60 : -60, 0);
        } else if (e.key === Qt.Key_Up || e.key === Qt.Key_Down) {
            if (far)
                words.step(0, e.key === Qt.Key_Up ? -1 : 1);
            else
                panBy(0, e.key === Qt.Key_Up ? 60 : -60);
        } else if (e.key === Qt.Key_Space)
            win.spaceHeld = true;
        else if (e.key === Qt.Key_Plus || e.key === Qt.Key_Equal)
            zoomAt(width / 2, height / 2, 1.2);
        else if (e.key === Qt.Key_Minus)
            zoomAt(width / 2, height / 2, 1 / 1.2);
        else if (e.key === Qt.Key_0)
            frameFile ? still.reset() : win.resetView();
        else if (!frameFile && e.key === Qt.Key_1)
            win.actualSize();
        else
            return e.key !== Qt.Key_Tab && e.key !== Qt.Key_Backtab;
        return true;
    }

    Connections {
        target: win
        function onEditingChanged() {
            picker.leave();
        }
    }
    Connections {
        target: win.player
        ignoreUnknownSignals: true
        function onPausedChanged() {
            if (win.player && !win.player.paused)
                picker.leave();
        }
    }
    Connections {
        target: studio
        function onUpdated() {
            if (picker.active && !picker.frameFile)
                studio.readText();
        }
    }
    Shortcut {
        sequences: [StandardKey.SelectAll]
        enabled: picker.active && picker.ready && picker.words.positioned && !win.panel
        onActivated: picker.words.selectAll()
    }

    Image {
        id: still
        property real zoom: 1
        property real panX: 0
        property real panY: 0
        readonly property real fit: implicitWidth ? Math.min(picker.width / implicitWidth, picker.height / implicitHeight) : 1
        function reset() {
            zoom = 1;
            panX = 0;
            panY = 0;
        }
        function clamp() {
            const x = Math.max(0, (implicitWidth * fit * zoom - picker.width) / 2);
            const y = Math.max(0, (implicitHeight * fit * zoom - picker.height) / 2);
            panX = Math.max(-x, Math.min(panX, x));
            panY = Math.max(-y, Math.min(panY, y));
        }
        function zoomAt(x, y, factor) {
            const old = zoom;
            zoom = Math.max(1, Math.min(32, zoom * factor));
            panX = x - picker.width / 2 - (x - picker.width / 2 - panX) * zoom / old;
            panY = y - picker.height / 2 - (y - picker.height / 2 - panY) * zoom / old;
            clamp();
        }
        visible: picker.frameFile.length > 0
        source: picker.frameFile ? "file://" + picker.frameFile : ""
        cache: false
        smooth: picker.ratio < 3
        x: picker.imageLeft
        y: picker.imageTop
        width: implicitWidth * picker.ratio
        height: implicitHeight * picker.ratio
    }

    TextOverlay {
        anchors.fill: parent
        origin: Qt.point(picker.imageLeft, picker.imageTop)
        ratio: picker.ratio
        hover: hand.under >= 0 && !hand.pressed ? hand.sample : picker.focusedLink
        Component.onCompleted: bind(picker.words)
    }
    Repeater {
        model: picker.targets
        Item {
            required property int index
            required property var modelData
            x: picker.imageLeft + modelData.box.x * picker.ratio
            y: picker.imageTop + modelData.box.y * picker.ratio
            width: modelData.box.width * picker.ratio
            height: modelData.box.height * picker.ratio
            activeFocusOnTab: true
            readonly property point center: Qt.point(modelData.box.x + modelData.box.width / 2, modelData.box.y + modelData.box.height / 2)
            Accessible.role: modelData.url ? Accessible.Link : Accessible.Button
            Accessible.name: picker.describe(modelData)
            function activate(event) {
                if (!event || !event.isAutoRepeat)
                    picker.words.activate(index);
            }
            Keys.onReturnPressed: e => activate(e)
            Keys.onEnterPressed: e => activate(e)
            Keys.onSpacePressed: e => activate(e)
            Accessible.onPressAction: activate()
            onActiveFocusChanged: {
                picker.focusedLink = activeFocus ? center : picker.noLink;
                if (!activeFocus)
                    return;
                const offset = (start, size, limit) => size > limit ? (limit - size) / 2 - start : start < 0 ? -start : Math.min(0, limit - start - size);
                picker.panBy(offset(x, width, picker.width), offset(y, height, picker.height));
            }
            Rectangle {
                anchors.fill: parent
                color: "transparent"
                visible: parent.activeFocus
                border.width: 1
                border.color: win.accentColor
            }
        }
    }

    MouseArea {
        id: hand
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        property point origin
        property point previous
        property bool panning: false
        property bool pulled: false
        property int clicks: 0
        property double pressedAt: 0
        property int pressedLink: -1
        readonly property point sample: picker.spot(mouseX, mouseY)
        readonly property int under: containsMouse && picker.targets.length ? picker.words.targetAt(sample, picker.reach) : -1
        readonly property string address: under >= 0 && picker.targets[under] ? picker.describe(picker.targets[under]) : ""
        cursorShape: panning ? Qt.ClosedHandCursor : win.spaceHeld ? Qt.OpenHandCursor
                    : under >= 0 && !pulled ? Qt.PointingHandCursor
                    : picker.words.reading || picker.ready && picker.words.positioned ? Qt.IBeamCursor : Qt.ArrowCursor
        onWheel: function (w) {
            const step = w.angleDelta.y || w.angleDelta.x;
            if (w.modifiers & Qt.ShiftModifier)
                picker.panBy(step / 2, 0);
            else
                picker.zoomAt(w.x, w.y, Math.pow(1.16, step / 120));
        }
        onPressed: function (m) {
            const near = Math.hypot(m.x - origin.x, m.y - origin.y) <= Qt.styleHints.mouseDoubleClickDistance;
            const now = Date.now();
            clicks = near && m.button === Qt.LeftButton && now - pressedAt < Qt.styleHints.mouseDoubleClickInterval ? clicks % 3 + 1 : 1;
            pressedAt = now;
            origin = previous = Qt.point(m.x, m.y);
            pulled = false;
            canvasKeys.forceActiveFocus();
            if (m.button === Qt.MiddleButton || win.spaceHeld) {
                panning = true;
                return;
            }
            const p = picker.spot(m.x, m.y);
            pressedLink = picker.words.targetAt(p, picker.reach);
            if (m.button === Qt.RightButton) {
                if (!picker.words.selected)
                    picker.words.press(p, 2, false, picker.reach);
                return;
            }
            picker.words.press(p, clicks, !!(m.modifiers & Qt.ShiftModifier), picker.reach);
        }
        onPositionChanged: function (m) {
            if (!pressed)
                return;
            if (panning) {
                picker.panBy(m.x - previous.x, m.y - previous.y);
                previous = Qt.point(m.x, m.y);
                return;
            }
            if (!(m.buttons & Qt.LeftButton))
                return;
            previous = Qt.point(m.x, m.y);
            if (!pulled && Math.hypot(m.x - origin.x, m.y - origin.y) < Qt.styleHints.startDragDistance)
                return;
            pulled = true;
            picker.words.drag(picker.spot(m.x, m.y));
        }
        onReleased: function (m) {
            const at = picker.spot(m.x, m.y);
            if (m.button === Qt.LeftButton && !panning && (pulled || Math.hypot(m.x - origin.x, m.y - origin.y) >= Qt.styleHints.startDragDistance)) {
                pulled = true;
                picker.words.drag(at);
            }
            const link = m.button === Qt.LeftButton && !pulled && !panning && clicks === 1 && !m.modifiers
                         && pressedLink >= 0 && pressedLink === picker.words.targetAt(at, picker.reach);
            if (pulled || panning || m.button !== Qt.LeftButton)
                clicks = 0;
            panning = pulled = false;
            if (!link || !picker.words.activate(pressedLink))
                picker.words.release();
        }
        onCanceled: {
            panning = pulled = false;
            picker.words.release();
        }
        Timer {
            interval: 16
            repeat: true
            running: picker.active && hand.pulled
            onTriggered: {
                const pull = (at, end) => at < 18 ? Math.min(14, 18 - at) : at > end - 18 ? Math.max(-14, end - 18 - at) : 0;
                const x = pull(hand.mouseX, hand.width), y = pull(hand.mouseY, hand.height);
                if (!x && !y)
                    return;
                const before = Qt.point(picker.imageLeft, picker.imageTop);
                picker.panBy(x, y);
                if (before.x !== picker.imageLeft || before.y !== picker.imageTop)
                    picker.words.drag(picker.spot(hand.mouseX, hand.mouseY));
            }
        }
        ToolTip {
            id: target
            visible: hand.address.length > 0 && hand.containsMouse && !hand.pressed
            delay: 120
            x: Math.max(4, Math.min(hand.mouseX - width / 2, picker.width - width - 4))
            y: hand.mouseY + 24 + height < picker.height ? hand.mouseY + 24 : hand.mouseY - height - 12
            width: Math.min(implicitWidth, picker.width - 20)
            text: hand.address
            padding: 9
            horizontalPadding: 13
            contentItem: LabelText {
                elide: Text.ElideMiddle
                text: target.text
                font.pixelSize: 13
                font.weight: Font.DemiBold
            }
            background: Rectangle {
                color: win.raised
            }
        }
    }

    Rectangle {
        id: header
        parent: win.contentItem
        visible: picker.active
        z: 6
        width: parent.width
        height: picker.barHeight
        color: win.headerColor
        readonly property bool narrow: width < (picker.words.failed ? 666 : 590)
        readonly property string status: picker.words.failed ? "Reading failed" : picker.words.empty ? "No text found" : picker.ready ? "Text ready" : "Reading text…"
        function announceStatus() {
            if (picker.active && Accessible.announce)
                Accessible.announce(status);
        }
        onVisibleChanged: announceStatus()
        onStatusChanged: announceStatus()
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
            onWheel: w => w.accepted = true
        }
        component Action: Tool {
            size: 19
            implicitHeight: 40
            implicitWidth: Math.max(42, labelWidth + 22)
            anchors.verticalCenter: parent.verticalCenter
            opacity: enabled ? 1 : .56
        }
        Row {
            x: 9
            height: parent.height
            spacing: 4
            Shape {
                id: spinner
                anchors.verticalCenter: parent.verticalCenter
                visible: picker.words.reading && picker.active
                width: 28
                height: 28
                ShapePath {
                    strokeWidth: 2
                    strokeColor: win.accentColor
                    fillColor: "transparent"
                    capStyle: ShapePath.RoundCap
                    PathAngleArc {
                        centerX: 14
                        centerY: 14
                        radiusX: 7
                        radiusY: 7
                        startAngle: -90
                        sweepAngle: 270
                    }
                }
                RotationAnimation on rotation {
                    from: 0
                    to: 360
                    duration: 900
                    loops: Animation.Infinite
                    running: spinner.visible && win.motion
                }
            }
            LabelText {
                anchors.verticalCenter: parent.verticalCenter
                visible: !picker.ready || !picker.words.positioned
                leftPadding: 8
                font.pixelSize: 15
                text: header.status
                Accessible.name: text
                Accessible.role: Accessible.StaticText
            }
            Action {
                visible: picker.words.failed
                glyph: "rotate"
                text: header.narrow ? "" : "Retry"
                hint: "Retry text recognition"
                onClicked: studio.readText(picker.frameFile)
            }
            Action {
                visible: picker.ready && picker.words.positioned
                glyph: "ocr"
                implicitWidth: 114
                text: "Select all"
                hint: "Select all text   Ctrl+A"
                onClicked: picker.words.selectAll()
            }
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 8
            height: parent.height
            spacing: 4
            Action {
                glyph: "translate"
                implicitWidth: header.narrow ? 42 : 117
                text: header.narrow ? "" : "Translate"
                hint: "Translate text with Google Translate"
                enabled: picker.ready
                onClicked: picker.words.translate()
            }
            Action {
                visible: win.enabledFeature("visual_search")
                glyph: "search"
                implicitWidth: header.narrow ? 42 : 98
                text: header.narrow ? "" : "Search"
                hint: "Search the web for text"
                enabled: picker.ready
                onClicked: picker.words.search()
            }
            Action {
                glyph: "copy"
                text: picker.words.selected ? "Copy" : "Copy all text"
                hint: text + "   Ctrl+C"
                enabled: picker.ready
                accent: true
                implicitWidth: 145
                onClicked: picker.copy()
            }
            Action {
                glyph: "close"
                hint: "Close text mode   Esc"
                onClicked: picker.leave()
            }
        }
    }
}
