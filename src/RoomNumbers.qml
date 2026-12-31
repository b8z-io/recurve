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

    function agree(part) { change((r) => r.check = r.check.filter((c) => c !== part)) }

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
    // What a file said, until someone who can see the room agrees.
    component Unsure: RowLayout {
        id: unsure
        signal agreed()
        spacing: 8
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("From the file. Correct it if it is wrong.")
            color: "#F2CC8F"
            font.pixelSize: 11
        }
        Button {
            objectName: "agree"
            text: qsTr("This is right")
            font.pixelSize: 11
            onClicked: unsure.agreed()
        }
    }
    readonly property int unchecked: room.check.length + room.things.filter((t) => t.check).length
    property string failure: ""
    Connections {
        target: measurer
        function onRoomFileFailed(why) { root.failure = why }
        function onRoomChanged() { root.failure = "" }
    }

    component Heading: Label {
        color: root.ink
        font.pixelSize: 13
        font.bold: true
        Layout.topMargin: 6
    }

    ColumnLayout {
        objectName: "roomForm"
        width: root.availableWidth - 12
        spacing: 6

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("In metres, facing the speakers. A few centimetres matter, so use a tape. Speakers: to the tweeter. Seat: where the microphone stood for the first position.")
            color: root.faint
            font.pixelSize: 12
        }
        Flow {
            Layout.fillWidth: true
            spacing: 6
            Button {
                text: qsTr("Open a room file…")
                font.pixelSize: 11
                onClicked: roomPicker.open(qsTr("Open a room file"))
            }
            Button {
                text: qsTr("Save…")
                font.pixelSize: 11
                enabled: root.unchecked === 0
                onClicked: roomPicker.save(qsTr("Save this room"), "room.json")
            }
            Button {
                objectName: "undoRoom"
                visible: measurer.canUndoRoom
                flat: true
                text: qsTr("Back to my room")
                font.pixelSize: 11
                onClicked: measurer.undoRoom()
            }
        }
        Label {
            Layout.fillWidth: true
            visible: root.failure !== ""
            wrapMode: Text.WordWrap
            text: root.failure
            color: "#E07A5F"
            font.pixelSize: 12
        }
        Heading { text: qsTr("Room") }
        Unsure { visible: root.room.check.indexOf("walls") >= 0; onAgreed: root.agree("walls") }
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
                Unsure { visible: root.room.check.indexOf(spot.modelData[0]) >= 0; onAgreed: root.agree(spot.modelData[0]) }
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
                readonly property var thing: root.room.things[index] || ({"name": "", "corner": [0, 0, 0], "size": [1, 1, 1], "soft": false})
                readonly property int thin: thing.size.indexOf(0) // the direction a panel is flat in, or -1
                function set(how) { root.change((r) => how(r.things[entry.index])) }
                // Flat in one direction, or in none.
                function flatten(axis) {
                    set((t) => {
                        for (var i = 0; i < 3; i++)
                            if (t.size[i] === 0)
                                t.size[i] = 0.4
                        if (axis >= 0)
                            t.size[axis] = 0
                    })
                }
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
                Unsure { visible: entry.thing.check === true; onAgreed: entry.set((t) => t.check = false) }
                RowLayout {
                    spacing: 12
                    Choice {
                        sides: 9
                        options: [["box", qsTr("Box")], ["panel", qsTr("Flat panel")]]
                        chosen: entry.thin < 0 ? "box" : "panel"
                        // Flat where it is thinnest already.
                        onPicked: (key) => {
                            var size = entry.thing.size
                            if (key !== chosen)
                                entry.flatten(key === "box" ? -1 : size.indexOf(Math.min(size[0], size[1], size[2])))
                        }
                    }
                    Choice {
                        sides: 9
                        options: [["hard", qsTr("Hard")], ["soft", qsTr("Soft")]]
                        chosen: entry.thing.soft ? "soft" : "hard"
                        onPicked: (key) => entry.set((t) => t.soft = key === "soft")
                    }
                }
                Choice {
                    visible: entry.thin >= 0
                    sides: 9
                    options: [["2", qsTr("Lies flat")], ["1", qsTr("Faces front")], ["0", qsTr("Faces the side")]]
                    chosen: String(entry.thin)
                    onPicked: (key) => entry.flatten(Number(key))
                }
                GridLayout {
                    columns: 3
                    columnSpacing: 8
                    rowSpacing: 4
                    Size { label: qsTr("From left wall"); value: entry.thing.corner[0]; onEdited: (v) => entry.set((t) => t.corner[0] = v) }
                    Size { label: qsTr("From front wall"); value: entry.thing.corner[1]; onEdited: (v) => entry.set((t) => t.corner[1] = v) }
                    Size { label: qsTr("From floor"); value: entry.thing.corner[2]; onEdited: (v) => entry.set((t) => t.corner[2] = v) }
                    Size { visible: entry.thin !== 0; label: qsTr("Left to right"); value: entry.thing.size[0]; onEdited: (v) => entry.set((t) => t.size[0] = Math.max(v, 0.05)) }
                    Size { visible: entry.thin !== 1; label: qsTr("Front to back"); value: entry.thing.size[1]; onEdited: (v) => entry.set((t) => t.size[1] = Math.max(v, 0.05)) }
                    Size { visible: entry.thin !== 2; label: qsTr("Bottom to top"); value: entry.thing.size[2]; onEdited: (v) => entry.set((t) => t.size[2] = Math.max(v, 0.05)) }
                }
            }
        }
        Heading { text: qsTr("Things in the room") }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Large ones between or beside the speakers and the seat matter most. Echoes are only ever put down to what is entered here.")
            color: root.faint
            font.pixelSize: 12
        }
        Flow {
            Layout.fillWidth: true
            visible: root.room.things.length < 12
            spacing: 6
            Repeater {
                // Name, corner, size and soft, roughly where such a thing goes.
                model: {
                    var w = root.room.width, l = root.room.length, seat = root.room.seat
                    return [
                        [qsTr("coffee table"), [seat[0] - 0.55, seat[1] - 1.2, 0.42], [1.1, 0.6, 0], false],
                        [qsTr("sofa"), [seat[0] - 1, seat[1] - 0.5, 0], [2, 0.9, 0.8], true],
                        [qsTr("TV"), [w / 2 - 0.6, 0.1, 0.6], [1.2, 0, 0.7], false],
                        [qsTr("cabinet"), [w / 2 - 0.75, 0, 0], [1.5, 0.45, 0.5], false],
                        [qsTr("bookcase"), [0, l * 0.6, 0], [0.3, 0.9, 1.9], false],
                        [qsTr("window"), [w, l / 2 - 0.6, 0.9], [0, 1.2, 1.2], false],
                        [qsTr("other"), [w / 2 - 0.25, l / 2 - 0.25, 0], [0.5, 0.5, 0.5], false]
                    ]
                }
                Button {
                    required property int index
                    required property var modelData
                    objectName: "addThing" + index
                    text: "+ " + modelData[0]
                    font.pixelSize: 11
                    onClicked: {
                        var one = {"name": modelData[0], "corner": modelData[1], "size": modelData[2], "soft": modelData[3]}
                        root.change((r) => r.things.push(one))
                    }
                }
            }
        }
        Button {
            objectName: "useRoom"
            Layout.fillWidth: true
            highlighted: true
            enabled: root.unchecked === 0
            text: root.unchecked > 0 ? qsTr("Still to check: %1").arg(root.unchecked)
                  : root.room.use ? qsTr("Show the findings") : qsTr("This is my room")
            onClicked: {
                root.change((r) => r.use = true)
                root.used()
            }
        }
    }
}
