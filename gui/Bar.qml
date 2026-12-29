import QtQuick

Item {
    id: base
    property bool floating: true
    MediaShade {
        anchors.bottom: parent.bottom
        height: base.height + win.shadeReach
        rotation: 180
        visible: base.floating
        z: -1
    }
}
