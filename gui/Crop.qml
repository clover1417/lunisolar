import QtQuick

Item {
    id: root
    property real sx
    property real sy
    property real ratio
    property rect port
    property rect area
    property string shape: "free"
    property bool upright: false
    property real tilt: 0
    readonly property bool turnable: shape.includes(":") && shape !== "1:1"
    readonly property int fullWidth: win.asset.width || 0
    readonly property int fullHeight: win.asset.height || 0
    readonly property bool changed: tilt !== 0 || area.x !== 0 || area.y !== 0 || area.width !== fullWidth || area.height !== fullHeight
    readonly property real aspect: {
        const sides = {
            original: [fullWidth, fullHeight],
            "1:1": [1, 1],
            "4:3": [4, 3],
            "3:2": [3, 2],
            "16:9": [16, 9]
        }[shape];
        return !sides || !sides[1] ? 0 : upright && turnable ? sides[1] / sides[0] : sides[0] / sides[1];
    }
    onFullWidthChanged: reset()
    onFullHeightChanged: reset()
    onVisibleChanged: if (visible)
        reset()
    Connections {
        target: studio
        function onUpdated() {
            root.reset();
        }
    }
    function reset() {
        shape = "free";
        upright = false;
        tilt = 0;
        area = Qt.rect(0, 0, fullWidth, fullHeight);
    }
    function turn() {
        upright = !upright;
        choose(shape);
    }
    function choose(key) {
        shape = key;
        if (!aspect)
            return;
        const w = Math.max(1, Math.round(Math.min(fullWidth, fullHeight * aspect)));
        const h = Math.max(1, Math.round(Math.min(fullHeight, fullWidth / aspect)));
        place(area.x + (area.width - w) / 2, area.y + (area.height - h) / 2, w, h);
    }
    function place(x, y, w, h) {
        area = Qt.rect(Math.max(0, Math.min(fullWidth - w, Math.round(x))), Math.max(0, Math.min(fullHeight - h, Math.round(y))), w, h);
    }
    function after(turn) {
        const a = area, right = fullWidth - a.x - a.width, below = fullHeight - a.y - a.height;
        return {
            flip: Qt.rect(right, a.y, a.width, a.height),
            flop: Qt.rect(a.x, below, a.width, a.height),
            left: Qt.rect(a.y, right, a.height, a.width),
            rotate: Qt.rect(below, a.x, a.height, a.width)
        }[turn];
    }
    function apply() {
        const a = area;
        if (changed && studio.change("crop", [Qt.point(a.x, a.y), Qt.point(a.x + a.width, a.y + a.height)], tilt))
            win.resetView();
    }
    function key(code, modifiers) {
        const x = code === Qt.Key_Left ? -1 : code === Qt.Key_Right ? 1 : 0;
        const y = code === Qt.Key_Up ? -1 : code === Qt.Key_Down ? 1 : 0;
        if (!x && !y)
            return false;
        const n = modifiers & Qt.ShiftModifier ? 10 : 1, a = area;
        if (modifiers & Qt.ControlModifier)
            stretch(a.x, a.y, 1, 1, a.width + x * n, a.height + y * n, aspect, y !== 0);
        else
            place(a.x + x * n, a.y + y * n, a.width, a.height);
        return true;
    }
    function stretch(px, py, dx, dy, w, h, sides, tall) {
        const roomX = dx > 0 ? fullWidth - px : dx < 0 ? px : 2 * Math.min(px, fullWidth - px);
        const roomY = dy > 0 ? fullHeight - py : dy < 0 ? py : 2 * Math.min(py, fullHeight - py);
        if (sides) {
            if (tall)
                w = h * sides;
            const most = Math.min(roomX, roomY * sides);
            w = Math.min(w, most);
            h = w / sides;
        }
        const least = Math.max(1, Math.ceil(12 / ratio));
        w = Math.max(Math.min(least, fullWidth), Math.min(Math.floor(roomX), Math.round(w)));
        h = Math.max(Math.min(least, fullHeight), Math.min(Math.floor(roomY), Math.round(h)));
        place(dx > 0 ? px : dx < 0 ? px - w : px - w / 2, dy > 0 ? py : dy < 0 ? py - h : py - h / 2, w, h);
    }
    Item {
        id: shade
        x: Math.max(root.port.x, root.sx)
        y: Math.max(root.port.y, root.sy)
        width: Math.min(root.port.x + root.port.width, root.sx + root.fullWidth * root.ratio) - x
        height: Math.min(root.port.y + root.port.height, root.sy + root.fullHeight * root.ratio) - y
        clip: true
        Repeater {
            model: 4
            Rectangle {
                required property int index
                readonly property real frameX: box.x - shade.x
                readonly property real frameY: box.y - shade.y
                color: win.canvasShade(.60)
                x: index === 3 ? frameX + box.width : 0
                y: index === 0 ? 0 : index === 1 ? frameY + box.height : frameY
                width: index < 2 ? parent.width : Math.max(0, index === 2 ? frameX : parent.width - x)
                height: index < 2 ? Math.max(0, index === 0 ? frameY : parent.height - y) : box.height
            }
        }
    }
    MouseArea {
        id: hand
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
        property int col: 0
        property int row: 0
        property string act
        property point from
        property rect old
        function nearest(at, low, size, reach) {
            const a = Math.abs(at - low), b = Math.abs(at - low - size);
            return Math.min(a, b) > reach ? 0 : a < b ? -1 : 1;
        }
        function find(x, y) {
            col = nearest(x, box.x, box.width, 18);
            row = nearest(y, box.y, box.height, 18);
            const across = x > box.x - 18 && x < box.x + box.width + 18, down = y > box.y - 18 && y < box.y + box.height + 18;
            if (across && down && col && row)
                return "size";
            col = nearest(x, box.x, box.width, 12);
            row = nearest(y, box.y, box.height, 12);
            const middleX = Math.abs(x - box.x - box.width / 2) < 20;
            const middleY = Math.abs(y - box.y - box.height / 2) < 20;
            if (down && col && !row && (root.changed || middleY) || across && row && !col && (root.changed || middleX))
                return "size";
            const inside = x > box.x && x < box.x + box.width && y > box.y && y < box.y + box.height;
            const over = x >= root.sx && x <= root.sx + root.fullWidth * root.ratio && y >= root.sy && y <= root.sy + root.fullHeight * root.ratio;
            return inside && root.changed ? "move" : over ? "draw" : "none";
        }
        function pixel(value, start, full, free) {
            let at = Math.max(0, Math.min(full, (value - start) / root.ratio));
            if (!free && at * root.ratio < 6)
                at = 0;
            if (!free && (full - at) * root.ratio < 6)
                at = full;
            return Math.round(at);
        }
        cursorShape: act === "pan" ? Qt.ClosedHandCursor : win.spaceHeld ? Qt.OpenHandCursor : act === "move" ? Qt.SizeAllCursor : act === "none" ? Qt.ArrowCursor : act !== "size" ? Qt.CrossCursor : !col ? Qt.SizeVerCursor : !row ? Qt.SizeHorCursor : col === row ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
        onWheel: w => win.zoomAt(w.x - root.port.x, w.y - root.port.y, Math.pow(1.16, w.angleDelta.y / 120))
        onPressed: m => {
            from = Qt.point(m.x, m.y);
            old = root.area;
            act = m.button === Qt.MiddleButton || win.spaceHeld ? "pan" : find(m.x, m.y);
        }
        onReleased: m => {
            if (pressedButtons === Qt.NoButton)
                updateFrame(m);
            act = find(m.x, m.y);
        }
        onCanceled: root.area = old
        onDoubleClicked: m => {
            if (m.button === Qt.LeftButton)
                root.apply();
        }
        onPositionChanged: m => {
            if (!pressed) {
                act = find(m.x, m.y);
                return;
            }
            updateFrame(m);
        }
        function updateFrame(m) {
            if (act === "pan") {
                win.panBy(m.x - from.x, m.y - from.y);
                from = Qt.point(m.x, m.y);
                return;
            }
            const a = old;
            if (act === "none")
                return;
            if (act === "move") {
                root.place(a.x + (m.x - from.x) / root.ratio, a.y + (m.y - from.y) / root.ratio, a.width, a.height);
                return;
            }
            const free = !!(m.modifiers & Qt.AltModifier);
            const x = pixel(m.x, root.sx, root.fullWidth, free), y = pixel(m.y, root.sy, root.fullHeight, free);
            if (act === "draw") {
                if (Math.hypot(m.x - from.x, m.y - from.y) < 4 && root.area === old)
                    return;
                const px = pixel(from.x, root.sx, root.fullWidth, true), py = pixel(from.y, root.sy, root.fullHeight, true);
                const w = Math.abs(x - px), h = Math.abs(y - py), sides = root.aspect || (m.modifiers & Qt.ShiftModifier ? 1 : 0);
                root.stretch(px, py, x < px ? -1 : 1, y < py ? -1 : 1, w, h, sides, h * sides > w);
                return;
            }
            const sides = root.aspect || (m.modifiers & Qt.ShiftModifier ? a.width / a.height : 0);
            const px = col < 0 ? a.x + a.width : a.x, py = row < 0 ? a.y + a.height : a.y;
            const w = Math.abs(x - px), h = Math.abs(y - py), dx = x < px ? -1 : 1, dy = y < py ? -1 : 1;
            if (col && row)
                root.stretch(px, py, dx, dy, w, h, sides, h * sides > w);
            else if (col)
                root.stretch(px, sides ? a.y + a.height / 2 : a.y, dx, sides ? 0 : 1, w, a.height, sides, false);
            else
                root.stretch(sides ? a.x + a.width / 2 : a.x, py, sides ? 0 : 1, dy, a.width, h, sides, true);
        }
    }
    Rectangle {
        id: box
        color: "transparent"
        border.color: "white"
        x: sx + area.x * ratio
        y: sy + area.y * ratio
        width: area.width * ratio
        height: area.height * ratio
        Repeater {
            model: 4
            Rectangle {
                required property int index
                width: index < 2 ? 1 : box.width
                height: index < 2 ? box.height : 1
                x: index < 2 ? box.width * (1 + index) / 3 : 0
                y: index < 2 ? 0 : box.height * (index - 1) / 3
                color: win.translucent(win.bright, .31)
            }
        }
        Repeater {
            model: 8
            Rectangle {
                required property int index
                property int col: [0, 1, 2, 0, 2, 0, 1, 2][index]
                property int row: [0, 0, 0, 1, 1, 2, 2, 2][index]
                visible: (col !== 1 || box.width > 60) && (row !== 1 || box.height > 60)
                width: col === 1 ? 24 : row === 1 ? 5 : 10
                height: row === 1 ? 24 : col === 1 ? 5 : 10
                radius: 5
                color: "white"
                border.color: win.edge
                x: col * box.width / 2 - width / 2
                y: row * box.height / 2 - height / 2
            }
        }
    }
    LabelText {
        text: area.width + " × " + area.height
        x: Math.max(8, Math.min(root.width - width - 8, box.x + (box.width - width) / 2))
        y: Math.max(root.port.y + 8, Math.min(root.port.y + root.port.height, box.y + box.height) - height - 12)
        style: Text.Outline
        styleColor: win.canvasColor
    }
}
