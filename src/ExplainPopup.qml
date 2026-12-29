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
        "timing": qsTr("How late each note arrives beyond what its loudness explains. Lower and flatter is tighter."),
        "check": qsTr("The correction played and measured for real, against the first position.")
    })
    // [badge, colour, title, text]
    readonly property var rows: {
        var list = []
        var i
        if (view === "fit") {
            var hints = shown.hints || []
            for (i = 0; i < hints.length; i++)
                list.push([hints[i].number, graph.colourOf(hints[i].kind), hints[i].title, hints[i].text])
        } else if (view === "filters") {
            var filters = shown.filters || []
            for (i = 0; i < filters.length; i++)
                list.push([filters[i].number, graph.colours[i % graph.colours.length], filters[i].title, filters[i].text])
        } else if (view === "timing") {
            if (measurer.result.timing)
                list.push(["i", "#B8A78E", qsTr("Timing"), measurer.result.timing])
            var echoes = shown.echoes || []
            for (i = 0; i < echoes.length; i++)
                list.push([i + 1, "#7FB0E0",
                           qsTr("Echo after %1 ms, %2 dB").arg(echoes[i].ms.toFixed(1)).arg(echoes[i].db.toFixed(0)),
                           qsTr("It travelled %1 m further than the direct sound. Look for a surface where speaker to surface to seat is that much longer.")
                               .arg(echoes[i].metres.toFixed(2))])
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
            spacing: 14
            Choice {
                options: [["fit", qsTr("Fit")], ["fft", qsTr("FFT")], ["decay", qsTr("Decay")], ["filters", qsTr("Filters")],
                          ["speaker", qsTr("Speaker")], ["timing", qsTr("Timing")], ["check", qsTr("Check")]]
                chosen: popup.view
                onPicked: (key) => popup.view = key
            }
            Choice {
                options: [["left", qsTr("Left")], ["right", qsTr("Right")]]
                chosen: popup.side
                onPicked: (key) => popup.side = key
            }
            CheckBox {
                objectName: "fftBox"
                visible: popup.view === "fit"
                text: qsTr("Show FFT")
                font.pixelSize: 12
                checked: measurer.showFft
                onToggled: measurer.showFft = checked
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
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: popup.about[popup.view]
            color: popup.faint
            font.pixelSize: 12
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 14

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
            ListView {
                id: list
                visible: popup.rows.length > 0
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
