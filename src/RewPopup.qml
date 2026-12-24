import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Lists what a running REW has measured, and imports the filters designed for
// one of them.
Popup {
    id: popup
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 520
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

    onOpened: rew.watching = true
    onClosed: rew.watching = false

    ColumnLayout {
        width: parent.width
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            Label {
                text: qsTr("Room EQ Wizard")
                color: popup.ink
                font.pixelSize: 17
            }
            Item { Layout.fillWidth: true }
            Label {
                text: rew.version
                textFormat: Text.PlainText
                color: popup.faint
                font.pixelSize: 11
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: popup.faint
            text: rew.state === "absent"
                  ? (Qt.platform.os === "windows"
                     ? qsTr("REW is not installed. Get version 5.40 or later from roomeqwizard.com, then come back.")
                     : qsTr("REW is not installed. Install roomeqwizard-beta from the AUR and jre17-openjdk, then come back."))
                : rew.state === "stopped"
                  ? qsTr("REW is not running, or its API is off. Start it here, or turn on the API in REW's preferences.")
                : rew.state === "starting"
                  ? qsTr("Starting REW…")
                : rew.measurements.length === 0
                  ? qsTr("Connected. Measure in REW, open EQ and run Match target, and the measurement shows up here.")
                  : qsTr("Pick the measurement whose EQ filters you want to use.")
        }

        BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: rew.state === "starting"
            running: visible
        }

        ListView {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 320)
            visible: rew.measurements.length > 0
            clip: true
            spacing: 6
            model: rew.measurements
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: RowLayout {
                required property var modelData
                width: ListView.view.width
                spacing: 10

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        text: modelData.title
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: popup.ink
                    }
                    Label {
                        Layout.fillWidth: true
                        text: modelData.date
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: popup.faint
                        font.pixelSize: 11
                    }
                }
                Button {
                    text: qsTr("Import")
                    onClicked: {
                        rew.importFilters(modelData.uuid, modelData.title)
                        popup.close()
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Close")
                onClicked: popup.close()
            }
            Button {
                visible: rew.state === "stopped"
                highlighted: true
                text: qsTr("Start REW")
                onClicked: rew.open()
            }
        }
    }
}
