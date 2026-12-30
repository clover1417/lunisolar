import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

Item {
    property alias fileOpen: opener
    property alias fileSave: saver
    property alias directory: folder
    property alias resize: sizeBox
    property alias confirmLoss: discard
    readonly property bool modalActive: saver.visible || discard.visible || sizeBox.visible
    FileDialog {
        id: opener
        title: win.comparePicking ? "Compare with" : "Open media"
        fileMode: win.comparePicking ? FileDialog.OpenFile : FileDialog.OpenFiles
        onAccepted: {
            const paths = selectedFiles.map(f => studio.local(f));
            if (win.comparePicking)
                studio.compare(paths[0]);
            else
                win.confirm(function () {
                    studio.open(paths);
                });
        }
    }
    ExportDialog {
        id: saver
    }
    FolderDialog {
        id: folder
        onAccepted: win.confirm(function () {
            studio.open([studio.local(folder.selectedFolder)]);
        })
    }
    Sheet {
        id: discard
        title: "Discard unsaved edits?"
        action: "Discard"
        destructive: true
        onRejected: win.pending = undefined
        LabelText {
            text: "The original file will stay unchanged."
            color: win.bright
        }
        onAccepted: {
            if (win.pending)
                win.pending();
            win.pending = undefined;
        }
    }
    Sheet {
        id: sizeBox
        focus: true
        title: "Resize image"
        action: "Resize"
        readonly property int fullWidth: win.asset.width || 1
        readonly property int fullHeight: win.asset.height || 1
        readonly property real pixels: Number(sizeW.text) * Number(sizeH.text)
        allowed: sizeW.acceptableInput && sizeH.acceptableInput && pixels <= 100000000 && (Number(sizeW.text) !== fullWidth || Number(sizeH.text) !== fullHeight)
        function scaleTo(percent) {
            sizeW.text = String(Math.max(1, Math.round(fullWidth * percent / 100)));
            sizeH.text = String(Math.max(1, Math.round(fullHeight * percent / 100)));
        }
        function submit() {
            if (allowed)
                accept();
        }
        component Size: Field {
            implicitWidth: 91
            horizontalAlignment: Text.AlignHCenter
            validator: IntValidator {
                bottom: 1
                top: 65535
            }
            onAccepted: sizeBox.submit()
            onActiveFocusChanged: if (activeFocus)
                selectAll()
        }
        Column {
            spacing: 14
            Row {
                spacing: 8
                Size {
                    id: sizeW
                    Accessible.name: "Width"
                    onTextEdited: {
                        if (lock.checked)
                            sizeH.text = String(Math.max(1, Math.round(Number(text) * sizeBox.fullHeight / sizeBox.fullWidth)));
                        percent.follow();
                    }
                }
                LabelText {
                    text: "×"
                    color: win.soft
                    anchors.verticalCenter: parent.verticalCenter
                }
                Size {
                    id: sizeH
                    Accessible.name: "Height"
                    onTextEdited: {
                        if (lock.checked)
                            sizeW.text = String(Math.max(1, Math.round(Number(text) * sizeBox.fullWidth / sizeBox.fullHeight)));
                        percent.follow();
                    }
                }
                Tool {
                    id: lock
                    checkable: true
                    checked: true
                    selected: checked
                    glyph: "link"
                    text: "Keep ratio"
                    onClicked: if (checked && sizeW.acceptableInput) {
                        sizeH.text = String(Math.max(1, Math.round(Number(sizeW.text) * sizeBox.fullHeight / sizeBox.fullWidth)));
                        percent.follow();
                    }
                }
            }
            Row {
                spacing: 8
                Field {
                    id: percent
                    implicitWidth: 91
                    horizontalAlignment: Text.AlignHCenter
                    Accessible.name: "Percent"
                    validator: DoubleValidator {
                        bottom: .01
                        top: 10000
                        decimals: 2
                        notation: DoubleValidator.StandardNotation
                        locale: "C"
                    }
                    function follow() {
                        text = String(Math.round(Number(sizeW.text) * 10000 / sizeBox.fullWidth) / 100);
                    }
                    onTextEdited: if (Number(text) > 0)
                        sizeBox.scaleTo(Number(text))
                    onAccepted: sizeBox.submit()
                    onActiveFocusChanged: if (activeFocus)
                        selectAll()
                }
                LabelText {
                    text: "%"
                    color: win.soft
                    anchors.verticalCenter: parent.verticalCenter
                }
                Repeater {
                    model: [25, 50, 75, 200]
                    Tool {
                        required property int modelData
                        text: modelData + "%"
                        labelSize: 14
                        implicitWidth: 50
                        selected: Number(percent.text) === modelData
                        onClicked: {
                            sizeBox.scaleTo(modelData);
                            percent.follow();
                        }
                    }
                }
            }
            LabelText {
                color: sizeBox.pixels > 100000000 ? win.bright : win.soft
                text: sizeBox.pixels > 100000000 ? "At most 100 megapixels" : sizeBox.fullWidth + " × " + sizeBox.fullHeight + "  →  " + (sizeW.text || 0) + " × " + (sizeH.text || 0)
            }
        }
        // Ready before the opening animation, so quick typing is not lost.
        onAboutToShow: {
            scaleTo(100);
            percent.follow();
            sizeW.focus = true;
            sizeW.selectAll();
        }
        onAccepted: win.resizeTo(Number(sizeW.text), Number(sizeH.text))
    }
}
