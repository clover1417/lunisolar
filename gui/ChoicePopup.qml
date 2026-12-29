import QtQuick
import QtQuick.Controls

Popup {
    id: choices
    margins: 10
    focus: true
    padding: 6
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    onAboutToShow: {
        if (win.playbackPopup && win.playbackPopup !== choices)
            win.playbackPopup.close();
        win.playbackPopup = choices;
    }
    onAboutToHide: {
        if (win.playbackPopup === choices) {
            win.playbackPopup = null;
            canvasKeys.forceActiveFocus();
            idle.restart();
        }
    }
    background: Rectangle {
        color: win.panelColor
    }
    enter: Transition {
        NumberAnimation {
            property: "opacity"
            from: 0
            to: 1
            duration: win.dismissTime
        }
        NumberAnimation {
            property: "scale"
            from: .94
            to: 1
            duration: win.revealTime
            easing.type: Easing.OutCubic
        }
    }
    exit: Transition {
        NumberAnimation {
            property: "opacity"
            to: 0
            duration: win.responseTime
        }
    }
}
