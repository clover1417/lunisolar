import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Sheet {
    id: sheet
    title: !win.asset.video ? "Save copy" : win.hasCut ? "Export clip" : "Export a copy"
    footer: null
    implicitWidth: Math.min(424, win.width - 30)
    property string destination
    property string error
    readonly property var audioTypes: ["m4a", "flac", "opus", "wav", "mp3"]
    readonly property var formats: win.asset.video ? (win.asset.audio ? audioTypes : ["mp4", "mkv", "webm", "mov"].concat(audioTypes)) : ["png", "jpg", "jpeg", "webp", "bmp", "tiff"]
    readonly property bool audioOnly: audioTypes.includes(format.currentText)
    readonly property string changes: {
        if (!win.player)
            return "";
        const parts = [];
        if (audioOnly && !win.asset.audio)
            parts.push("Audio only");
        if (win.player.muted && !audioOnly)
            parts.push("Without audio");
        if (win.player.reversed)
            parts.push("Reversed");
        if (win.player.speed !== 1)
            parts.push(win.player.speed + "× speed");
        return parts.join("   ·   ");
    }
    function submit() {
        if (studio.busy)
            return;
        let name = filename.text.trim();
        if (!name || name.indexOf("/") >= 0) {
            error = "Choose a file name without slashes.";
            return;
        }
        if (!/\.[^.]+$/.test(name))
            name += "." + format.currentText;
        if (sheet.formats.indexOf(name.split(".").pop().toLowerCase()) < 0) {
            error = "Choose a format from the list.";
            return;
        }
        const path = studio.exportTarget(destination, name);
        if (!path.toString()) {
            error = "Choose an unused name and an existing folder.";
            return;
        }
        if (win.submit(path))
            accept();
        else
            error = "Could not export. Check the name, format and location.";
    }
    onAboutToShow: {
        const target = studio.local(studio.suggested(""));
        const i = target.lastIndexOf("/");
        destination = target.substring(0, i) || "/";
        chooser.currentFolder = "file://" + destination.split("/").map(part => encodeURIComponent(part)).join("/");
        filename.text = target.substring(i + 1);
        format.currentIndex = Math.max(0, formats.indexOf(filename.text.split(".").pop().toLowerCase()));
        error = "";
    }
    onOpened: {
        filename.forceActiveFocus();
        filename.selectAll();
    }
    FolderDialog {
        id: chooser
        title: "Export folder"
        onAccepted: {
            sheet.destination = studio.local(selectedFolder);
            sheet.error = "";
        }
    }
    Shortcut {
        sequence: "Alt+D"
        enabled: sheet.visible
        onActivated: chooser.open()
    }
    contentItem: ColumnLayout {
        spacing: 12
        ColumnLayout {
            visible: win.hasCut || sheet.changes.length > 0
            spacing: 5
            Layout.fillWidth: true
            RowLayout {
                visible: win.hasCut
                Layout.fillWidth: true
                LabelText {
                    text: win.trimTime(win.trimIn) + " to " + win.trimTime(win.trimOut)
                    color: win.soft
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 11
                }
                LabelText {
                    text: "Duration   " + win.trimTime((win.trimOut - win.trimIn) / (win.player ? win.player.speed : 1))
                    color: win.accentColor
                    Accessible.name: "Output " + text
                }
            }
            LabelText {
                visible: !!text
                text: sheet.changes
                color: win.soft
                Layout.fillWidth: true
                wrapMode: Text.Wrap
            }
        }
        RowLayout {
            spacing: 8
            Field {
                id: filename
                Layout.fillWidth: true
                Accessible.name: "File name"
                onAccepted: sheet.submit()
                onTextEdited: {
                    sheet.error = "";
                    let i = sheet.formats.indexOf(text.split(".").pop().toLowerCase());
                    if (i >= 0)
                        format.currentIndex = i;
                }
            }
            Tool {
                id: format
                property int currentIndex: 0
                readonly property string currentText: sheet.formats[currentIndex]
                text: currentText.toUpperCase()
                glyph: "down"
                hint: "File format"
                showHint: !formatsMenu.visible
                onClicked: formatsMenu.visible ? formatsMenu.close() : formatsMenu.open()
                Popup {
                    id: formatsMenu
                    x: format.width - width
                    y: format.height + 5
                    width: Math.min(285, sheet.availableWidth)
                    margins: 8
                    focus: true
                    padding: 8
                    onOpened: choices.itemAt(format.currentIndex).forceActiveFocus(Qt.TabFocusReason)
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                    background: Rectangle {
                        color: win.raised
                    }
                    contentItem: Grid {
                        columns: 3
                        spacing: 3
                        Repeater {
                            id: choices
                            model: sheet.formats
                            Tool {
                                required property int index
                                required property string modelData
                                width: Math.floor((formatsMenu.availableWidth - 6) / 3)
                                text: modelData.toUpperCase()
                                selected: index === format.currentIndex
                                Keys.onPressed: event => {
                                    const step = event.key === Qt.Key_Left ? -1 : event.key === Qt.Key_Right ? 1 :
                                                 event.key === Qt.Key_Up ? -3 : event.key === Qt.Key_Down ? 3 : 0;
                                    if (!step)
                                        return;
                                    const next = Math.min(choices.count - 1, Math.max(0, index + step));
                                    choices.itemAt(next).forceActiveFocus(Qt.TabFocusReason);
                                    event.accepted = true;
                                }
                                onClicked: {
                                    format.currentIndex = index;
                                    sheet.error = "";
                                    filename.text = filename.text.replace(/\.[^.]+$/, "") + "." + modelData;
                                    formatsMenu.close();
                                    filename.forceActiveFocus();
                                }
                            }
                        }
                    }
                    enter: Transition {
                        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: win.responseTime }
                    }
                }
            }
        }
        RowLayout {
            Tool {
                glyph: "folder"
                hint: "Choose folder  Alt+D"
                onClicked: chooser.open()
            }
            LabelText {
                text: sheet.destination
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                color: win.soft
            }
        }
        LabelText {
            visible: !!sheet.error
            text: sheet.error
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: win.destructiveColor
        }
        RowLayout {
            Item {
                Layout.fillWidth: true
            }
            Tool {
                text: "Cancel"
                onClicked: sheet.reject()
            }
            Tool {
                text: win.asset.video ? "Export" : "Save"
                glyph: "save"
                primary: true
                implicitWidth: labelWidth + 32
                enabled: !studio.busy && !!filename.text.trim()
                onClicked: sheet.submit()
            }
        }
    }
}
