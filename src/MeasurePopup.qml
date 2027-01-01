import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Sweep the speakers, look at the room, choose a target, use the result.
Popup {
    id: popup
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 32 : 900, 900)
    modal: true
    focus: true
    padding: 16
    height: Math.min(implicitHeight, parent ? parent.height - 16 : 760)
    // A stray click must not throw a measurement away; Escape stops the sound.
    closePolicy: Popup.CloseOnEscape
    background: Rectangle {
        radius: Math.min(6, theme.radius)
        color: "#1B1817"
        border.color: "#2C2726"
    }

    readonly property color ink: "#E5DCCC"
    readonly property color faint: "#9C9188"
    readonly property color warn: "#D8B77F"
    readonly property bool measured: measurer.positions > 0
    readonly property bool asking: measurer.question !== ""
    readonly property var places: [
        qsTr("Put the microphone where your head normally is, at ear height."),
        qsTr("Move the microphone 20–30 cm to the left of your seat."),
        qsTr("Now 20–30 cm to the right of your seat."),
        qsTr("Now 20–30 cm forward of your seat."),
        qsTr("Last one: 20–30 cm behind your seat."),
        qsTr("Five positions is enough. Any more, keep them close to your seat.")
    ]

    onOpened: measurer.refreshDevices()
    onClosed: measurer.stop()

    ExplainPopup { id: explain; objectName: "explainPopup" }

    function indexOf(devices, name) {
        for (var i = 0; i < devices.length; i++)
            if (devices[i].name === name)
                return i
        return -1
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Label {
                text: qsTr("Measure the room")
                color: popup.ink
                font.pixelSize: 17
            }
            Item { Layout.fillWidth: true }
            CheckBox {
                visible: popup.measured
                text: qsTr("Show FFT")
                font.pixelSize: 12
                padding: 0
                checked: measurer.showFft
                onToggled: measurer.showFft = checked
            }
            Label {
                text: qsTr("Positions measured: %1").arg(measurer.positions)
                color: popup.faint
                font.pixelSize: 12
            }
        }

        GridLayout {
            Layout.fillWidth: true
            columns: 4
            columnSpacing: 10
            rowSpacing: 6
            enabled: !measurer.busy

            Label { text: qsTr("Speakers"); color: popup.faint; font.pixelSize: 12 }
            ComboBox {
                objectName: "outputBox"
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                model: measurer.outputs
                textRole: "description"
                currentIndex: popup.indexOf(measurer.outputs, measurer.output)
                displayText: currentIndex < 0 ? qsTr("Choose…") : currentText
                onActivated: (i) => measurer.output = measurer.outputs[i].name
            }
            Label { text: qsTr("Microphone"); color: popup.faint; font.pixelSize: 12 }
            ComboBox {
                objectName: "microphoneBox"
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                model: measurer.microphones
                textRole: "description"
                currentIndex: popup.indexOf(measurer.microphones, measurer.microphone)
                displayText: currentIndex < 0 ? qsTr("Choose…") : currentText
                onActivated: (i) => measurer.microphone = measurer.microphones[i].name
            }

            Label { text: qsTr("Calibration"); color: popup.faint; font.pixelSize: 12 }
            Button {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                text: measurer.calibrationName !== "" ? measurer.calibrationName : qsTr("Load file…")
                onClicked: calibrationPicker.open(qsTr("Microphone calibration file"))
                ToolTip.visible: hovered
                ToolTip.text: qsTr("UMIK-1: the 90° file with it pointing up. OmniMic: its .omn file. Recurve remembers one for each microphone.")
            }
            Label { text: qsTr("Sweep level"); color: popup.faint; font.pixelSize: 12 }
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Slider {
                    id: level
                    Layout.fillWidth: true
                    from: -45
                    to: -12
                    stepSize: 1
                    snapMode: Slider.SnapAlways
                    onMoved: measurer.levelDb = value
                    Binding {
                        level.value: measurer.levelDb
                        when: !level.pressed
                    }
                    ToolTip.visible: hovered && !pressed
                    ToolTip.delay: 600
                    ToolTip.text: qsTr("Start low. The speakers' own volume counts too.")
                }
                Label {
                    Layout.preferredWidth: 50
                    horizontalAlignment: Text.AlignRight
                    text: measurer.levelDb.toFixed(0) + " dB"
                    color: popup.ink
                    font.pixelSize: 12
                }
            }
        }

        // The speakers without the room. Optional, and best done first.
        RowLayout {
            Layout.fillWidth: true
            enabled: !measurer.busy
            spacing: 10
            Label { text: qsTr("Speakers up close"); color: popup.faint; font.pixelSize: 12 }
            Button {
                objectName: "closeLeftButton"
                text: measurer.leftClose ? qsTr("Left ✓") : qsTr("Measure left")
                onClicked: measurer.measureClose("left")
            }
            Button {
                objectName: "closeRightButton"
                text: measurer.rightClose ? qsTr("Right ✓") : qsTr("Measure right")
                onClicked: measurer.measureClose("right")
            }
            Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                color: popup.faint
                font.pixelSize: 11
                text: measurer.leftClose && measurer.rightClose
                      ? (measurer.fullRange ? qsTr("Used to correct the drivers and cabinets.")
                                            : qsTr("Known, but only used with Range on Full."))
                      : qsTr("Mic 50 cm in front, level with the tweeter.")
            }
        }

        // What to do now, or what is happening.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 62
            radius: Math.min(4, theme.radius)
            color: "#151212"

            RowLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        font.pixelSize: 13
                        color: measurer.error !== "" ? "#E4A099" : popup.asking ? popup.warn : popup.ink
                        text: measurer.error !== "" ? measurer.error
                            : popup.asking ? measurer.question
                            : measurer.state === "waiting" ? qsTr("Keep quiet. The sweep is about to start…")
                            : measurer.state === "left" ? qsTr("Left speaker…")
                            : measurer.state === "right" ? qsTr("Right speaker…")
                            : measurer.state === "timing" ? qsTr("Three short chirps, to time left against right…")
                            : popup.places[Math.min(measurer.positions, popup.places.length - 1)]
                    }
                    ProgressBar {
                        Layout.fillWidth: true
                        visible: measurer.busy
                        indeterminate: measurer.state === "waiting"
                        value: measurer.progress
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: !measurer.busy && measurer.error === ""
                        elide: Text.ElideRight
                        font.pixelSize: 11
                        color: popup.faint
                        text: popup.asking ? measurer.questionHint
                            : measurer.advice !== "" ? measurer.advice
                            : qsTr("Pause all music first. You will hear a rising tone from each speaker.")
                    }
                }

                Button {
                    objectName: "removeButton"
                    visible: popup.measured && !measurer.busy && !popup.asking
                    text: qsTr("Remove last")
                    onClicked: measurer.removeLast()
                }
                Button {
                    objectName: "keepButton"
                    visible: popup.asking
                    highlighted: true
                    text: qsTr("Keep it")
                    onClicked: measurer.keep()
                }
                Button {
                    objectName: "measureButton"
                    highlighted: !popup.asking
                    text: measurer.busy ? qsTr("Stop") : popup.asking ? qsTr("Measure again") : qsTr("Measure")
                    onClicked: measurer.busy ? measurer.stop() : measurer.measure()
                }
            }
        }

        RoomCurve {
            side: sides.shown
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 90
            Layout.preferredHeight: 200
        }

        RowLayout {
            Layout.fillWidth: true
            enabled: popup.measured && !measurer.busy
            opacity: enabled ? 1 : 0.4
            spacing: 10

            Label { text: qsTr("Target"); color: popup.faint; font.pixelSize: 12 }
            Choice {
                options: [["flat", qsTr("Flat")], ["warm", qsTr("Warm")], ["harman", qsTr("Harman")]]
                chosen: measurer.target
                onPicked: (key) => measurer.target = key
            }
            // Choosing a speaker here only changes which curve is drawn.
            Choice {
                id: sides
                property string shown: "left"
                options: [["both", qsTr("Together")], ["left", qsTr("Left")], ["right", qsTr("Right")]]
                chosen: measurer.separate ? shown : "both"
                onPicked: (key) => {
                    measurer.separate = key !== "both"
                    if (key !== "both")
                        shown = key
                }
            }
            ToneSlider {
                visible: measurer.target !== "flat"
                text: qsTr("Bass")
                hint: qsTr("How much bass the target asks for.")
                low: 0
                high: 10
                gain: measurer.bassDb
                onMoved: (v) => measurer.bassDb = v
            }
            ToneSlider {
                text: qsTr("Treble")
                hint: qsTr("Added above about 4 kHz, on top of the correction.")
                low: 0
                high: 6
                gain: measurer.trebleDb
                onMoved: (v) => measurer.trebleDb = v
            }
        }

        RowLayout {
            Layout.fillWidth: true
            enabled: popup.measured && !measurer.busy
            opacity: enabled ? 1 : 0.4
            spacing: 10

            Label { text: qsTr("Range"); color: popup.faint; font.pixelSize: 12 }
            Choice {
                options: [["bass", qsTr("Bass")], ["full", qsTr("Full")]]
                chosen: measurer.fullRange && measurer.leftClose && measurer.rightClose ? "full" : "bass"
                enabled: measurer.leftClose && measurer.rightClose
                opacity: enabled ? 1 : 0.5
                onPicked: (key) => measurer.fullRange = key === "full"
            }
            Label { visible: measurer.canTime; text: qsTr("Timing"); color: popup.faint; font.pixelSize: 12 }
            Choice {
                visible: measurer.canTime
                options: [["off", qsTr("Off")], ["align", qsTr("L/R")], ["full", qsTr("Full", "all the timing there is")]]
                chosen: measurer.timing
                onPicked: (key) => measurer.timing = key
            }
            Choice {
                objectName: "timingButton"
                visible: measurer.canTime
                enabled: measurer.result.ok === true
                sides: 9
                options: [["timing", "?"]]
                onPicked: (key) => {
                    explain.view = key
                    explain.open()
                }
                HoverHandler { id: overTiming }
                ToolTip.visible: overTiming.hovered
                ToolTip.text: qsTr("See what the timing does")
            }
            ToneSlider {
                text: qsTr("Strength")
                hint: qsTr("How much of the correction to make. Less keeps more of the room's own character.")
                low: 0
                high: 100
                step: 5
                unit: "%"
                gain: measurer.strength
                onMoved: (v) => measurer.strength = v
            }
            ToneSlider {
                text: qsTr("Soften")
                hint: qsTr("A broad cut around 3 kHz, where harshness lives.")
                low: 0
                high: 6
                gain: measurer.softenDb
                onMoved: (v) => measurer.softenDb = v
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                color: popup.measured && !measurer.result.ok ? popup.warn : popup.faint
                text: !popup.measured ? qsTr("Nothing changes in your sound until you press Use this.")
                    : !measurer.result.ok ? measurer.result.error
                    : qsTr("Bass error %1 dB now, %2 dB after. %3 bands, preamp %4 dB.")
                          .arg(measurer.result.before.toFixed(1)).arg(measurer.result.after.toFixed(1))
                          .arg(measurer.result.bands).arg(measurer.result.preamp.toFixed(1))
            }
            Button {
                visible: popup.measured && !measurer.busy
                text: startOver.armed ? qsTr("Really clear?") : qsTr("Start over")
                onClicked: {
                    if (startOver.armed)
                        measurer.startOver()
                    startOver.armed = !startOver.armed && popup.measured
                }
                Timer {
                    id: startOver
                    property bool armed: false
                    interval: 3000
                    running: armed
                    onTriggered: armed = false
                }
            }
            Button {
                objectName: "checkButton"
                visible: popup.measured && !measurer.busy
                enabled: measurer.result.ok === true
                text: qsTr("Check it")
                onClicked: measurer.check()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("With the microphone at your seat: plays the correction and measures it")
            }
            Button {
                objectName: "explainButton"
                enabled: !popup.measured || measurer.result.ok === true
                text: popup.measured ? qsTr("Explain…") : qsTr("Room…")
                onClicked: {
                    // Before anything is measured there is only the room to look at.
                    if (!popup.measured)
                        explain.view = "room"
                    explain.open()
                }
            }
            Button {
                text: qsTr("Close")
                onClicked: popup.close()
            }
            Button {
                objectName: "useButton"
                highlighted: true
                enabled: popup.measured && measurer.result.ok === true && !measurer.busy
                text: qsTr("Use this")
                onClicked: {
                    measurer.apply()
                    popup.close()
                }
            }
        }
    }
}
