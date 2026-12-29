import QtQuick
import QtQuick.Controls

Dialog {
    id: box
    anchors.centerIn: parent
    modal: true
    padding: 23
    implicitWidth: Math.min(404, win.width - 26)
    closePolicy: Popup.CloseOnEscape
    property string action: "Apply"
    property bool destructive: false
    property bool allowed: true
    onOpened: if (destructive)
        cancelButton.forceActiveFocus(Qt.PopupFocusReason)
    header: LabelText {
        text: box.title
        horizontalAlignment: Text.AlignLeft
        rightPadding: 23
        leftPadding: 23
        topPadding: 21
        font.pixelSize: 20
        font.letterSpacing: -.8
        font.weight: Font.DemiBold
    }
    background: Rectangle {
        color: win.headerColor
    }
    Overlay.modal: Rectangle {
        color: win.modalShade
        Behavior on opacity {
            NumberAnimation {
                duration: win.dismissTime
            }
        }
    }
    footer: Item {
        implicitHeight: 54
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 18
            spacing: 10
            Tool {
                id: cancelButton
                text: "Cancel"
                KeyNavigation.tab: confirmButton
                onClicked: box.reject()
            }
            Tool {
                id: confirmButton
                text: box.action
                primary: !box.destructive
                KeyNavigation.backtab: cancelButton
                horizontalPadding: 16
                implicitWidth: labelWidth + 36
                danger: box.destructive
                enabled: box.allowed
                onClicked: box.accept()
            }
        }
    }
    enter: Transition {
        ParallelAnimation {
            NumberAnimation {
                property: "opacity"
                from: 0
                to: 1
                duration: win.revealTime
            }
            NumberAnimation {
                property: "scale"
                from: .975
                to: 1
                duration: win.revealTime
                easing.type: Easing.OutCubic
            }
        }
    }
    exit: Transition {
        NumberAnimation {
            property: "opacity"
            from: 1
            to: 0
            duration: win.dismissTime
        }
    }
}
