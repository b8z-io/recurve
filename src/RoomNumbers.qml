import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The room's sizes, typed in from a tape measure.
ScrollView {
    id: root
    signal used()

    readonly property var room: measurer.room
    readonly property color ink: "#E5DCCC"
    readonly property color faint: "#9C9188"

    contentWidth: availableWidth
    clip: true

    function change(how) {
        var next = JSON.parse(JSON.stringify(room))
        how(next)
        measurer.setRoom(JSON.stringify(next))
    }

    component Size: ColumnLayout {
        id: size
        property string label
        property real value
        signal edited(real value)
        spacing: 1
        Layout.fillWidth: true
        // Typing ends the field's own binding, and dragging still has to show.
        onValueChanged: if (!field.activeFocus) field.text = Number(value).toFixed(field.decimals)
        Label {
            Layout.fillWidth: true
            elide: Text.ElideRight
            text: size.label
            color: root.faint
            font.pixelSize: 10
        }
        NumberField {
            id: field
            Layout.fillWidth: true
            Accessible.name: size.label
            from: 0
            to: 30
            onEdited: (value) => {
                size.edited(value)
                // Held inside the walls, it may not be what was typed.
                field.value = Qt.binding(() => size.value)
            }
            value: size.value
        }
    }
    component Heading: Label {
        color: root.ink
        font.pixelSize: 13
        font.bold: true
        Layout.topMargin: 6
    }

    ColumnLayout {
        width: root.availableWidth - 12
        spacing: 6

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("In metres, facing the speakers. A few centimetres matter, so use a tape. Speakers: to the tweeter. Seat: where the microphone stood for the first position.")
            color: root.faint
            font.pixelSize: 12
        }
        Heading { text: qsTr("Room") }
        RowLayout {
            spacing: 8
            Size { objectName: "roomWidth"; label: qsTr("Left to right"); value: root.room.width; onEdited: (v) => root.change((r) => r.width = v) }
            Size { label: qsTr("Front to back"); value: root.room.length; onEdited: (v) => root.change((r) => r.length = v) }
            Size { label: qsTr("Height"); value: root.room.height; onEdited: (v) => root.change((r) => r.height = v) }
        }
        Repeater {
            model: [["left", qsTr("Left speaker")], ["right", qsTr("Right speaker")], ["seat", qsTr("Seat")]]
            ColumnLayout {
                id: spot
                required property var modelData
                Layout.fillWidth: true
                spacing: 4
                Heading { text: spot.modelData[1] }
                RowLayout {
                    spacing: 8
                    Repeater {
                        model: [qsTr("From left wall"), qsTr("From front wall"), qsTr("Height")]
                        Size {
                            required property int index
                            required property string modelData
                            label: modelData
                            value: root.room[spot.modelData[0]][index]
                            onEdited: (v) => root.change((r) => r[spot.modelData[0]][index] = v)
                        }
                    }
                }
            }
        }
        Repeater {
            model: root.room.things.length
            ColumnLayout {
                id: entry
                required property int index
                readonly property var thing: root.room.things[index] || ({"name": "", "upright": false, "corner": [0, 0, 0], "across": 0, "along": 0})
                Layout.fillWidth: true
                spacing: 4
                RowLayout {
                    Layout.topMargin: 6
                    TextField {
                        Layout.fillWidth: true
                        implicitHeight: 32
                        padding: 6
                        font.pixelSize: 12
                        maximumLength: 40
                        Accessible.name: qsTr("Name")
                        text: entry.thing.name
                        onEditingFinished: if (text !== entry.thing.name) root.change((r) => r.things[entry.index].name = text)
                    }
                    Button {
                        flat: true
                        text: qsTr("Remove")
                        font.pixelSize: 11
                        onClicked: root.change((r) => r.things.splice(entry.index, 1))
                    }
                }
                GridLayout {
                    columns: 3
                    columnSpacing: 8
                    rowSpacing: 4
                    Size { label: qsTr("From left wall"); value: entry.thing.corner[0]; onEdited: (v) => root.change((r) => r.things[entry.index].corner[0] = v) }
                    Size { label: qsTr("From front wall"); value: entry.thing.corner[1]; onEdited: (v) => root.change((r) => r.things[entry.index].corner[1] = v) }
                    Size { label: entry.thing.upright ? qsTr("Bottom edge, height") : qsTr("Height"); value: entry.thing.corner[2]; onEdited: (v) => root.change((r) => r.things[entry.index].corner[2] = v) }
                    Size { label: qsTr("Left to right"); value: entry.thing.across; onEdited: (v) => root.change((r) => r.things[entry.index].across = v) }
                    Size { label: entry.thing.upright ? qsTr("Bottom to top") : qsTr("Front to back"); value: entry.thing.along; onEdited: (v) => root.change((r) => r.things[entry.index].along = v) }
                }
            }
        }
        RowLayout {
            Layout.topMargin: 6
            visible: root.room.things.length < 12
            Button {
                objectName: "addDesk"
                text: qsTr("+ Desk or table")
                font.pixelSize: 11
                onClicked: root.change((r) => r.things.push({"name": qsTr("desk"), "upright": false, "corner": [0.5, 0.8, 0.74], "across": 1.4, "along": 0.7}))
            }
            Button {
                text: qsTr("+ Screen")
                font.pixelSize: 11
                onClicked: root.change((r) => r.things.push({"name": qsTr("screen"), "upright": true, "corner": [0.8, 0.8, 0.85], "across": 0.8, "along": 0.36}))
            }
        }
        Button {
            objectName: "useRoom"
            Layout.fillWidth: true
            highlighted: true
            text: root.room.use ? qsTr("Show the findings") : qsTr("This is my room")
            onClicked: {
                root.change((r) => r.use = true)
                root.used()
            }
        }
    }
}
