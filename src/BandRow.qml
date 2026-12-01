import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One editable band. The required properties are the model's roles; edits go
// back through the backend, which updates the curve and the live graph.
Rectangle {
    id: row
    required property int index
    required property int bandNumber
    required property bool bandEnabled
    required property int bandType
    required property real bandFreq
    required property real bandGain
    required property real bandQ

    implicitHeight: 42
    // A vertical ListView does not stretch its delegates here, so take the
    // view's width explicitly or the row lays itself out in its own width.
    width: ListView.view ? ListView.view.width : implicitWidth
    color: row.index % 2 === 0 ? "transparent" : "#161312"

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 16
        spacing: 8

        Label {
            Layout.preferredWidth: 20
            text: row.bandNumber
            horizontalAlignment: Text.AlignRight
            color: "#6F665F"
            font.pixelSize: 12
        }

        Switch {
            Layout.preferredWidth: 48
            Layout.alignment: Qt.AlignVCenter
            checked: row.bandEnabled
            onToggled: backend.setBand(row.index, "enabled", checked)
        }

        Button {
            id: typeButton
            Layout.preferredWidth: 46
            Layout.preferredHeight: 30
            flat: true
            text: ["PK", "LS", "HS"][row.bandType]
            onClicked: backend.setBand(row.index, "type", (row.bandType + 1) % 3)
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Peak, low shelf, high shelf")
        }

        NumberField {
            Layout.preferredWidth: 82
            value: row.bandFreq
            from: 10
            to: 20000
            decimals: 1
            onEdited: (v) => backend.setBand(row.index, "freq", v)
        }
        Label {
            text: "Hz"
            color: "#6F665F"
            font.pixelSize: 12
            Layout.preferredWidth: 20
        }

        NumberField {
            Layout.preferredWidth: 74
            value: row.bandGain
            from: -30
            to: 24
            decimals: 2
            onEdited: (v) => backend.setBand(row.index, "gain", v)
        }
        Label {
            text: "dB"
            color: "#6F665F"
            font.pixelSize: 12
            Layout.preferredWidth: 20
        }

        NumberField {
            Layout.preferredWidth: 76
            value: row.bandQ
            from: 0.10
            to: 20.0
            decimals: 3
            onEdited: (v) => backend.setBand(row.index, "q", v)
        }

        Item { Layout.fillWidth: true }
    }
}
