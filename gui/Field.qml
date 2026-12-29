import QtQuick
import QtQuick.Controls

TextField {
    id: f
    implicitHeight: win.toolTarget
    font.pixelSize: 17
    leftPadding: 12
    rightPadding: 12
    color: win.bright
    placeholderTextColor: win.soft
    selectByMouse: true
    selectionColor: win.accentColor
    selectedTextColor: win.canvasColor
    background: Rectangle {
        color: win.canvasColor
        Rectangle {
            width: parent.width
            height: f.activeFocus ? 2 : 1
            anchors.bottom: parent.bottom
            color: f.activeFocus ? win.accentColor : win.muted
            Behavior on color {
                ColorAnimation { duration: win.responseTime }
            }
        }
    }
}
