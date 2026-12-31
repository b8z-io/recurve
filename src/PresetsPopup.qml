import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Saves what is playing as a preset, and plays, renames and deletes the others.
Popup {
    id: popup
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 560
    modal: true
    focus: true
    padding: 22
    closePolicy: Popup.CloseOnEscape
    background: Rectangle {
        radius: Math.min(6, theme.radius)
        color: "#1B1817"
        border.color: "#2C2726"
    }

    readonly property color ink: "#E5DCCC"
    readonly property color faint: "#9C9188"
    property string renaming: "" // the file whose name is being typed

    function save() {
        if (backend.savePreset(nameField.text))
            popup.close()
    }

    // Not in the row: a new name makes the rows anew, the asking one included.
    function rename(file, name) {
        if (backend.renamePreset(file, name))
            renaming = ""
    }

    // Playing one marks it, which makes the rows anew as well.
    function play(file) {
        backend.loadPreset(file)
        nameField.text = backend.presetName
    }

    onAboutToShow: {
        renaming = ""
        nameField.text = backend.presetName
    }
    onOpened: {
        nameField.forceActiveFocus()
        nameField.selectAll()
    }

    ColumnLayout {
        width: parent.width
        spacing: 14

        Label {
            text: qsTr("Presets")
            color: popup.ink
            font.pixelSize: 17
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            TextField {
                id: nameField
                objectName: "presetNameField"
                Layout.fillWidth: true
                placeholderText: qsTr("Name, e.g. Living room 13 Sep")
                onAccepted: popup.save()
            }
            Button {
                objectName: "savePresetButton"
                highlighted: true
                enabled: nameField.text.trim() !== ""
                text: backend.presets.some(p => p.file === backend.presetFile(nameField.text))
                      ? qsTr("Replace") : qsTr("Save")
                onClicked: popup.save()
            }
        }

        ListView {
            objectName: "presetList"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 340)
            clip: true
            spacing: 2
            model: backend.presets
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: RowLayout {
                id: row
                required property var modelData
                readonly property bool typing: popup.renaming === modelData.file

                width: ListView.view.width - 12
                spacing: 4

                ColumnLayout {
                    visible: !row.typing
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.name
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: row.modelData.current ? theme.accent : popup.ink
                    }
                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.current ? qsTr("In use, saved %1").arg(row.modelData.saved)
                                                    : qsTr("Saved %1").arg(row.modelData.saved)
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: popup.faint
                        font.pixelSize: 11
                    }
                }
                TextField {
                    id: newName
                    objectName: "rename-" + row.modelData.file
                    visible: row.typing
                    Layout.fillWidth: true
                    onAccepted: popup.rename(row.modelData.file, newName.text)
                    onVisibleChanged: {
                        if (!visible)
                            return
                        text = row.modelData.name
                        forceActiveFocus()
                        selectAll()
                    }
                }

                Button {
                    visible: !row.typing && !row.modelData.current
                    flat: true
                    text: qsTr("Play")
                    onClicked: popup.play(row.modelData.file)
                }
                Button {
                    objectName: "renameButton-" + row.modelData.file
                    flat: true
                    text: row.typing ? qsTr("OK") : qsTr("Rename")
                    onClicked: {
                        if (row.typing)
                            popup.rename(row.modelData.file, newName.text)
                        else
                            popup.renaming = row.modelData.file
                    }
                }
                Button {
                    objectName: "deleteButton-" + row.modelData.file
                    flat: true
                    text: row.typing ? qsTr("Cancel") : qsTr("Delete")
                    onClicked: {
                        if (row.typing)
                            popup.renaming = ""
                        else
                            backend.deletePreset(row.modelData.file)
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Button {
                objectName: "undoDeleteButton"
                visible: backend.deletedPreset !== ""
                text: qsTr("Undo delete")
                onClicked: backend.undoDeletePreset()
            }
            Label {
                Layout.fillWidth: true
                visible: backend.deletedPreset !== ""
                text: backend.deletedPreset
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: popup.faint
                font.pixelSize: 12
            }
            Item { Layout.fillWidth: true; visible: backend.deletedPreset === "" }
            Button {
                text: qsTr("Close")
                onClicked: popup.close()
            }
        }
    }
}
