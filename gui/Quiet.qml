import QtQuick

Item {
    id: quiet
    property bool busy: false
    property bool hidePointer: false
    property int delay: 2000
    readonly property bool hold: busy || press.active
    property point spot: Qt.point(-9, -9)

    function restart() {
        countdown.restart();
    }
    function wake() {
        win.hiddenControls = false;
        countdown.restart();
    }
    function moved(at) {
        if (Math.abs(at.x - spot.x) + Math.abs(at.y - spot.y) < 3)
            return;
        spot = Qt.point(at.x, at.y);
        wake();
    }
    onHoldChanged: countdown.restart()

    // Covers the window only while the controls are away, otherwise buttons below would lose their hover.
    Item {
        anchors.fill: parent
        visible: !win.chrome || win.hiddenControls && quiet.hidePointer
        HoverHandler {
            cursorShape: Qt.BlankCursor
            onPointChanged: if (hovered)
                quiet.moved(point.position)
        }
    }
    PointHandler {
        id: press
        acceptedButtons: Qt.AllButtons
        // No hover events arrive during a drag, so the place where it ends is kept here.
        onPointChanged: if (active)
            quiet.spot = Qt.point(point.position.x, point.position.y)
    }
    Timer {
        id: countdown
        interval: quiet.delay
        running: true
        onTriggered: {
            if (quiet.hold || !win.chrome || studio.smoke)
                return;
            win.hiddenControls = true;
            if (!canvasKeys.activeFocus)
                canvasKeys.forceActiveFocus();
        }
    }
}
