import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// What the sweeps heard, what each part of the correction is for, and what no
// correction can mend.
Popup {
    id: popup
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: parent ? Math.min(parent.width - 24, 1300) : 900
    height: parent ? Math.min(parent.height - 24, 900) : 600
    modal: true
    focus: true
    padding: 18
    closePolicy: Popup.CloseOnEscape
    background: Rectangle {
        radius: Math.min(6, theme.radius)
        color: "#1B1817"
        border.color: "#2C2726"
    }

    readonly property color ink: "#E5DCCC"
    readonly property color faint: "#9C9188"
    property string view: "fit"
    property string side: "left"
    property int chosen: -1
    readonly property var curves: measurer.result.curves || ({})
    readonly property var shown: curves[side] || curves[side + "Shared"] || curves.both || ({})
    readonly property var about: ({
        "fit": qsTr("The room against the target. Letters mark what stands out; the list says why and what is done about it."),
        "fft": qsTr("The raw FFT at your seat, with nothing smoothed. The fine teeth are echoes; they change with every centimetre, so only the broad shape is corrected."),
        "decay": qsTr("What is left of each bass note as time goes on. A peak that still stands in the last colours is a note the room keeps ringing."),
        "filters": qsTr("Every filter's own shape. Point at one in the list to pick it out."),
        "speaker": qsTr("The speaker without the room, from the sweep up close. Straighter is more neutral."),
        "timing": qsTr("How late each note arrives beyond what its loudness explains. Lower and flatter is tighter. Nothing can make the bass come sooner, so all else waits for it."),
        "room": qsTr("Where the echoes and the bass come from, worked out from your room's sizes. Under Measurements, type them in or drag the speakers and the seat. Nothing here changes the correction."),
        "check": qsTr("The correction played and measured for real, against the first position.")
    })
    readonly property var place: measurer.place[side] || ({})
    readonly property bool numbers: typing || !roomKnown
    property bool solid: false // the Room view in three dimensions
    property bool typing: false // the Room view's numbers instead of what they explain
    readonly property bool roomKnown: measurer.room.use === true
    // What the room adds to a boom or a dip of the fit, by its letter.
    function causeOf(letter) {
        var causes = place.causes || []
        for (var i = 0; i < causes.length; i++)
            if (causes[i].letter === letter)
                return "\n" + causes[i].text
        return ""
    }
    // [badge, colour, title, text, and in the Room view the path or the note]
    readonly property var rows: {
        var list = []
        var i
        if (view === "fit") {
            var hints = shown.hints || []
            for (i = 0; i < hints.length; i++)
                list.push([hints[i].number, graph.colourOf(hints[i].kind), hints[i].title,
                           hints[i].text + causeOf(hints[i].number)])
        } else if (view === "filters") {
            var filters = shown.filters || []
            for (i = 0; i < filters.length; i++)
                list.push([filters[i].number, graph.colours[i % graph.colours.length], filters[i].title, filters[i].text])
        } else if (view === "timing") {
            if (measurer.result.timing)
                list.push(["i", "#B8A78E", qsTr("Timing"), measurer.result.timing])
            if (shown.slippedMs)
                list.push(["!", "#E07A5F", qsTr("This sweep slipped"),
                           qsTr("Treble and midrange came %1 ms apart, which no room does. The echoes below cannot be trusted. Start over and measure again.").arg(Math.abs(shown.slippedMs).toFixed(1))])
            var named = roomKnown ? place.echoes || [] : []
            var echoes = shown.echoes || []
            for (i = 0; i < echoes.length; i++) {
                if (named.length === echoes.length)
                    list.push([i + 1, "#7FB0E0", named[i].title, named[i].text])
                else
                    list.push([i + 1, "#7FB0E0",
                               qsTr("Echo after %1 ms, %2 dB").arg(echoes[i].ms.toFixed(1)).arg(echoes[i].db.toFixed(0)),
                               qsTr("It travelled %1 m further than the direct sound. Enter your room's sizes under Room to see which surface it came off.")
                                   .arg(echoes[i].metres.toFixed(2))])
            }
        } else if (view === "room" && roomKnown) {
            var notes = measurer.place.notes || []
            for (i = 0; i < notes.length; i++)
                list.push(["i", "#B8A78E", notes[i].title, notes[i].text, -1, []])
            var heard = place.echoes || []
            for (i = 0; i < heard.length; i++)
                list.push([heard[i].number, heard[i].path < 0 ? "#776D66" : plan.colours[i % plan.colours.length],
                           heard[i].title, heard[i].text, heard[i].path, []])
            var causes = place.causes || []
            for (i = 0; i < causes.length; i++)
                list.push([causes[i].letter, graph.colourOf(causes[i].mode.length ? "boom" : "dip"),
                           causes[i].title, causes[i].text, causes[i].path, causes[i].mode])
            if (measurer.positions === 0)
                list.push(["i", "#B8A78E", qsTr("Not measured yet"),
                           qsTr("Measure at your seat, and what the microphone hears is matched to these paths.")])
            var held = measurer.place.modes || []
            list.push(["♪", "#B8A78E", qsTr("Notes this room holds"),
                       held.map(function(hz) { return Math.round(hz) }).join(", ") + " Hz. "
                       + qsTr("Worked out from the walls alone; real walls give a little.")])
        }
        return list
    }

    onViewChanged: chosen = -1
    onSideChanged: chosen = -1

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: popup.width < 1000 ? 6 : 14
            Choice {
                sides: popup.width < 1000 ? 8 : 12
                options: [["fit", qsTr("Fit")], ["room", qsTr("Room")], ["fft", qsTr("FFT")], ["decay", qsTr("Decay")], ["filters", qsTr("Filters")],
                          ["speaker", qsTr("Speaker")], ["timing", qsTr("Timing")], ["check", qsTr("Check")]]
                chosen: popup.view
                onPicked: (key) => popup.view = key
            }
            Choice {
                options: [["left", qsTr("Left")], ["right", qsTr("Right")]]
                chosen: popup.side
                onPicked: (key) => popup.side = key
            }
            Item { Layout.fillWidth: true }
            Button {
                objectName: "reportButton"
                enabled: measurer.positions > 0 && !measurer.busy
                text: qsTr("Save report")
                onClicked: backend.note(measurer.saveReport())
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Everything measured, as one file in Documents")
            }
            Button {
                text: qsTr("Close")
                onClicked: popup.close()
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 14
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: popup.about[popup.view]
                color: popup.faint
                font.pixelSize: 12
            }
            CheckBox {
                objectName: "fftBox"
                visible: popup.view === "fit"
                text: qsTr("Show FFT")
                font.pixelSize: 12
                checked: measurer.showFft
                onToggled: measurer.showFft = checked
            }
            Choice {
                visible: popup.view === "room"
                options: [["plan", qsTr("Plan")], ["solid", qsTr("3D")]]
                chosen: popup.solid ? "solid" : "plan"
                onPicked: (key) => popup.solid = key === "solid"
            }
            Choice {
                visible: popup.view === "room"
                options: [["found", qsTr("Findings")], ["numbers", qsTr("Measurements")]]
                chosen: popup.numbers ? "numbers" : "found"
                onPicked: (key) => popup.typing = key === "numbers"
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 14

            ColumnLayout {
                visible: popup.view !== "room"
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 8

                ExplainGraph {
                    id: graph
                    objectName: "explainGraph"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    data_: popup.shown
                    view: popup.view
                    fine: measurer.showFft
                    chosen: popup.chosen
                }
                DrumHit {
                    objectName: "drumHit"
                    visible: popup.view === "timing" && hits.length > 1
                    Layout.fillWidth: true
                    hits: popup.shown.hit || []
                    lined: measurer.result.lined === true
                }
            }
            RoomPlan {
                id: plan
                objectName: "roomPlan"
                visible: popup.view === "room" && !popup.solid
                Layout.fillWidth: true
                Layout.fillHeight: true
                movable: popup.numbers
                rightSide: popup.side === "right"
                path: (popup.rows[popup.chosen] || [])[4] === undefined ? -1 : popup.rows[popup.chosen][4]
                mode: (popup.rows[popup.chosen] || [])[5] || []
            }
            RoomSpace {
                objectName: "roomSpace"
                visible: popup.view === "room" && popup.solid
                Layout.fillWidth: true
                Layout.fillHeight: true
                rightSide: plan.rightSide
                path: plan.path
                mode: plan.mode
            }
            RoomNumbers {
                objectName: "roomNumbers"
                visible: popup.view === "room" && popup.numbers
                Layout.preferredWidth: 330
                Layout.fillHeight: true
                onUsed: popup.typing = false
            }
            ListView {
                id: list
                visible: popup.rows.length > 0 && !(popup.view === "room" && popup.numbers)
                Layout.preferredWidth: Math.min(330, popup.width * 0.34)
                Layout.fillHeight: true
                clip: true
                spacing: 6
                model: popup.rows
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    id: row
                    required property int index
                    required property var modelData
                    width: list.width - 10
                    height: words.implicitHeight + 16
                    radius: Math.min(4, theme.radius)
                    color: popup.chosen === index ? "#2A2321" : "#151212"

                    HoverHandler { onHoveredChanged: popup.chosen = hovered ? row.index : (popup.chosen === row.index ? -1 : popup.chosen) }
                    TapHandler { onTapped: popup.chosen = row.index }

                    Rectangle {
                        id: dot
                        x: 8
                        y: 8
                        width: 20
                        height: 20
                        radius: 10
                        color: row.modelData[1]
                        Label {
                            anchors.centerIn: parent
                            text: row.modelData[0]
                            color: "#121010"
                            font.pixelSize: 11
                            font.bold: true
                        }
                    }
                    Column {
                        id: words
                        x: 38
                        y: 8
                        width: parent.width - 46
                        spacing: 2
                        Label {
                            width: parent.width
                            wrapMode: Text.WordWrap
                            text: row.modelData[2]
                            color: popup.ink
                            font.pixelSize: 13
                        }
                        Label {
                            width: parent.width
                            wrapMode: Text.WordWrap
                            text: row.modelData[3]
                            color: popup.faint
                            font.pixelSize: 12
                        }
                    }
                }
            }
        }
    }
}
