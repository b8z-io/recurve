import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1020
    // Room for a title bar and a taskbar on small screens.
    height: Math.max(minimumHeight, Math.min(840, Screen.desktopAvailableHeight - 40))
    minimumWidth: 860
    minimumHeight: 600
    visible: true
    title: "Recurve"
    color: "#121010"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    readonly property color accent: theme.accent
    readonly property color panel: "#1B1817"
    readonly property color line: "#2C2726"
    readonly property color ink: "#E5DCCC"
    readonly property color dim: "#9C9188"

    property bool helpVisible: false

    Shortcut { sequence: "Space"; enabled: !measurePopup.visible; context: Qt.ApplicationShortcut; onActivated: backend.bypass = !backend.bypass }
    Shortcut { sequence: "I"; enabled: !measurePopup.visible; context: Qt.ApplicationShortcut; onActivated: picker.open(qsTr("Import REW filters")) }
    Shortcut { sequence: "W"; enabled: !measurePopup.visible; context: Qt.ApplicationShortcut; onActivated: rewPopup.open() }
    Shortcut { sequence: "M"; enabled: !measurePopup.visible; context: Qt.ApplicationShortcut; onActivated: measurePopup.open() }
    Shortcut { sequences: [StandardKey.Save]; context: Qt.ApplicationShortcut; onActivated: presetsPopup.open() }
    Shortcut { sequence: "L"; enabled: !measurePopup.visible; context: Qt.ApplicationShortcut; onActivated: analyser.view = analyser.view === "live" ? "curve" : "live" }
    Shortcut { sequence: "S"; enabled: !measurePopup.visible; context: Qt.ApplicationShortcut; onActivated: analyser.view = analyser.view === "seat" ? "curve" : "seat" }
    Shortcut { sequence: "R"; enabled: !measurePopup.visible; context: Qt.ApplicationShortcut; onActivated: backend.resetFlat() }
    Shortcut { sequence: "E"; enabled: !measurePopup.visible; context: Qt.ApplicationShortcut; onActivated: backend.startEngine() }
    Shortcut { sequence: "D"; enabled: !measurePopup.visible; context: Qt.ApplicationShortcut; onActivated: backend.makeDefault() }
    Shortcut { sequence: "Q"; enabled: !measurePopup.visible; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut {
        sequence: "Escape"
        context: Qt.ApplicationShortcut
        onActivated: {
            win.helpVisible = false
            presetsPopup.close()
            rewPopup.close()
        }
    }

    // REW writes a file; dragging it in is quicker than any dialog.
    DropArea {
        anchors.fill: parent
        onDropped: (drop) => {
            if (drop.hasUrls && drop.urls.length > 0)
                backend.importFile(drop.urls[0])
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 62
            color: win.panel

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 18
                anchors.rightMargin: 18
                spacing: 12

                Label {
                    text: "Recurve"
                    color: "#F3EBDD"
                    font.pixelSize: 21
                    font.bold: true
                }
                Label {
                    text: qsTr("parametric room correction") + "  " + Qt.application.version
                    color: win.dim
                    font.pixelSize: 12
                }

                Rectangle {
                    Layout.preferredHeight: 24
                    Layout.preferredWidth: stateLabel.implicitWidth + 18
                    radius: Math.min(4, theme.radius)
                    color: backend.engineState === "live" ? "#25301F"
                         : backend.engineState !== "offline" ? "#33291C" : "#33211F"
                    border.color: backend.engineState === "live" ? "#3C5230"
                                : backend.engineState !== "offline" ? "#57442A" : "#57332F"

                    Label {
                        id: stateLabel
                        anchors.centerIn: parent
                        font.pixelSize: 11
                        text: backend.engineHelp.badge
                        color: backend.engineState === "live" ? "#B9CFA7"
                             : backend.engineState !== "offline" ? "#D8B77F" : "#E4A099"
                    }
                }

                Item { Layout.fillWidth: true }

                Button {
                    visible: backend.engineLive && !backend.isDefaultSink
                    text: qsTr("Use Recurve")
                    highlighted: true
                    onClicked: backend.makeDefault()
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Make this the output everything plays through")
                }

                Button {
                    id: outputButton
                    // Elsewhere the system picks the output.
                    visible: backend.engineLive && Qt.platform.os === "linux"
                    text: qsTr("Output")
                    onClicked: outputPopup.open()
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Choose which speaker or output Recurve feeds")
                }

                CheckBox {
                    objectName: "fairBox"
                    text: qsTr("Same loudness")
                    font.pixelSize: 12
                    checked: backend.fair
                    onToggled: backend.fair = checked
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Bypass plays as loud as the correction, so louder cannot pass for better")
                }
                Button {
                    text: backend.bypass ? qsTr("Bypassed") : qsTr("Bypass")
                    checkable: true
                    checked: backend.bypass
                    onToggled: backend.bypass = checked
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: win.line
        }

        Item {
            id: curveArea
            Layout.fillWidth: true
            Layout.preferredHeight: 280

            RowLayout {
                id: graphBar
                anchors { left: parent.left; right: parent.right; top: parent.top }
                anchors { leftMargin: 16; rightMargin: 16; topMargin: 8 }
                height: 28
                spacing: 12

                Choice {
                    objectName: "graphChoice"
                    options: [["curve", qsTr("Correction")], ["seat", qsTr("At your seat")], ["live", qsTr("Live")]]
                    chosen: analyser.view
                    onPicked: (key) => analyser.view = key
                }
                Label {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    color: win.dim
                    font.pixelSize: 11
                    text: analyser.view === "seat" ? (measurer.positions > 0 ? qsTr("What should reach your ears: your room plus the correction. Only for the speakers and the seat you measured.") : "")
                        : analyser.view === "curve" ? qsTr("What Recurve does to the sound, not what you hear. A cut here tames a boom in the room.")
                        : Qt.platform.os === "linux" ? qsTr("The music on its way to your speakers, after the correction. The room is not in it.")
                                                     : qsTr("The music Windows is playing. The room is not in it.")
                }
            }

            // Listens only while it can be seen, and never during a sweep.
            Binding {
                target: analyser
                property: "running"
                value: analyser.view === "live" && backend.engineLive && !measurePopup.visible
                       && win.visible && win.visibility !== Window.Minimized
            }

            Curve {
                visible: analyser.view === "curve"
                anchors { fill: parent; margins: 12; topMargin: 38 }
            }
            RoomCurve {
                objectName: "seatCurve"
                visible: analyser.view === "seat"
                playing: true
                side: backend.side
                anchors { fill: parent; margins: 12; topMargin: 38 }
            }
            Bars {
                objectName: "bars"
                visible: analyser.view === "live"
                anchors { fill: parent; margins: 12; topMargin: 38 }
            }

            Rectangle {
                anchors.fill: parent
                visible: !backend.engineLive
                color: "#E6121010"

                ColumnLayout {
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 60, 560)
                    spacing: 10

                    Label {
                        Layout.fillWidth: true
                        text: backend.engineHelp.title || ""
                        color: win.ink
                        font.pixelSize: 19
                        horizontalAlignment: Text.AlignHCenter
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        horizontalAlignment: Text.AlignHCenter
                        color: win.dim
                        text: backend.engineHelp.text || ""
                    }
                    Row {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 10
                        Button {
                            visible: text !== ""
                            highlighted: true
                            text: backend.engineHelp.action || ""
                            onClicked: backend.startEngine()
                        }
                        Button {
                            visible: text !== ""
                            text: backend.engineHelp.other || ""
                            onClicked: backend.keepOtherSettings()
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: win.line
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 36
            color: "#171414"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 8

                Item { Layout.preferredWidth: 20 }
                Label {
                    text: qsTr("ON")
                    color: "#6F665F"
                    font.pixelSize: 10
                    Layout.preferredWidth: 48
                    horizontalAlignment: Text.AlignHCenter
                }
                Label {
                    text: qsTr("TYPE")
                    color: "#6F665F"
                    font.pixelSize: 10
                    Layout.preferredWidth: 46
                    horizontalAlignment: Text.AlignHCenter
                }
                Label {
                    text: qsTr("FREQUENCY")
                    color: "#6F665F"
                    font.pixelSize: 10
                    Layout.preferredWidth: 110
                    horizontalAlignment: Text.AlignHCenter
                }
                Label {
                    text: qsTr("GAIN")
                    color: "#6F665F"
                    font.pixelSize: 10
                    Layout.preferredWidth: 102
                    horizontalAlignment: Text.AlignHCenter
                }
                Label {
                    text: qsTr("Q")
                    color: "#6F665F"
                    font.pixelSize: 10
                    Layout.preferredWidth: 80
                    horizontalAlignment: Text.AlignHCenter
                }
                Item { Layout.fillWidth: true }
                Label {
                    visible: backend.needsRestart
                    text: qsTr("Press E to restart the audio engine for this")
                    color: "#D8B77F"
                    font.pixelSize: 11
                }
                Choice {
                    objectName: "sideChoice"
                    options: [["both", qsTr("Both speakers")], ["left", qsTr("Left")], ["right", qsTr("Right")]]
                    chosen: backend.side
                    onPicked: (key) => backend.side = key
                }
            }
        }

        ListView {
            id: bandList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: backend.bands
            delegate: BandRow {}
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: win.line
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 52
            color: win.panel

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 10

                ToneSlider {
                    objectName: "bassSlider"
                    text: qsTr("Bass")
                    hint: qsTr("Raise or lower everything below about 100 Hz. Double-click for zero.")
                    gain: backend.bass
                    onMoved: (v) => backend.bass = v
                }
                Item { Layout.preferredWidth: 12 }
                ToneSlider {
                    objectName: "trebleSlider"
                    text: qsTr("Treble")
                    hint: qsTr("Raise or lower everything above about 4 kHz. Double-click for zero.")
                    gain: backend.treble
                    onMoved: (v) => backend.treble = v
                }

                Item { Layout.preferredWidth: 12 }
                Label {
                    text: qsTr("Preamp")
                    color: win.dim
                    font.pixelSize: 12
                }
                NumberField {
                    Layout.preferredWidth: 84
                    Layout.preferredHeight: 34
                    value: backend.preamp
                    from: -30
                    to: 24
                    decimals: 1
                    onEdited: (v) => backend.preamp = v
                }
                Label {
                    text: "dB"
                    color: win.dim
                    font.pixelSize: 12
                }

                Label {
                    Layout.preferredWidth: 92
                    horizontalAlignment: Text.AlignRight
                    // Room for rounding: a safe preamp lands on zero.
                    readonly property bool hot: backend.peakDb > 0.1
                    text: qsTr("Peak %1 dB").arg((backend.peakDb > 0 ? "+" : "") + backend.peakDb.toFixed(1))
                    color: hot ? "#D8B77F" : win.dim
                    font.pixelSize: 12
                    ToolTip.visible: peakHover.hovered
                    ToolTip.text: hot ? qsTr("Loud music can clip. Lower the preamp by this much to be safe.")
                                      : qsTr("The highest point of the curve. At or below zero nothing can clip.")
                    HoverHandler { id: peakHover }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 68
            color: win.panel

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 10

                Label {
                    text: qsTr("Preset")
                    color: win.dim
                    font.pixelSize: 12
                }

                ComboBox {
                    id: presetBox
                    Layout.preferredWidth: 190
                    model: backend.presets
                    textRole: "name"
                    valueRole: "file"
                    displayText: backend.presetName !== "" ? backend.presetName : qsTr("Unsaved")
                    currentIndex: backend.presets.findIndex(p => p.name === backend.presetName)
                    onActivated: backend.loadPreset(currentValue)
                }

                Button {
                    text: qsTr("Presets…")
                    onClicked: presetsPopup.open()
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Save, rename and delete presets")
                }
                Button {
                    text: qsTr("Measure…")
                    onClicked: measurePopup.open()
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Measure the room with a microphone and work out the correction")
                }
                Button {
                    text: qsTr("Import REW…")
                    onClicked: picker.open(qsTr("Import REW filters"))
                }
                Button {
                    text: qsTr("From REW…")
                    onClicked: rewPopup.open()
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Take filters straight from a running Room EQ Wizard")
                }
                Button {
                    text: qsTr("Flat")
                    onClicked: backend.resetFlat()
                }

                Item { Layout.fillWidth: true }
                Button {
                    objectName: "timingButton"
                    visible: backend.hasTiming
                    checkable: true
                    checked: backend.timed
                    text: backend.timed ? qsTr("Timing on") : qsTr("Timing off")
                    onToggled: backend.timed = checked
                    ToolTip.visible: hovered
                    ToolTip.text: backend.timingText
                }
            }
        }
    }

    // A message about what just happened, click to dismiss.
    Rectangle {
        id: toast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 132
        width: Math.min(parent.width - 48, toastText.implicitWidth + 36)
        height: 38
        radius: Math.min(4, theme.radius)
        color: "#2A2321"
        border.color: "#3D332F"
        visible: backend.message !== ""
        z: 5

        Label {
            id: toastText
            anchors.centerIn: parent
            text: backend.message
            color: win.ink
            font.pixelSize: 12
        }

        MouseArea {
            anchors.fill: parent
            onClicked: backend.clearMessage()
        }

        Timer {
            id: toastTimer
            interval: 8000
            onTriggered: backend.clearMessage()
        }

        Connections {
            target: backend
            function onMessageChanged() {
                if (backend.message !== "")
                    toastTimer.restart()
            }
        }
    }

    PresetsPopup { id: presetsPopup }

    RewPopup { id: rewPopup }

    MeasurePopup { id: measurePopup }

    Popup {
        id: outputPopup
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        modal: true
        focus: true
        padding: 22
        closePolicy: Popup.CloseOnEscape

        // Re-read each time it opens: devices come and go.
        property var devices: []
        onOpened: devices = backend.availableOutputs()

        ColumnLayout {
            width: parent.width
            spacing: 12

            Label {
                text: qsTr("Recurve output")
                color: win.ink
                font.pixelSize: 17
            }

            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Correction plays into this speaker or output.")
                color: win.dim
            }

            Repeater {
                model: outputPopup.devices
                delegate: Button {
                    required property var modelData
                    Layout.fillWidth: true
                    text: modelData.description
                    ToolTip.visible: hovered
                    ToolTip.text: modelData.name
                    onClicked: {
                        backend.routeTo(modelData.name)
                        outputPopup.close()
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: outputPopup.devices.length === 0
                text: qsTr("No outputs found yet.")
                color: win.dim
            }

            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Close")
                    onClicked: outputPopup.close()
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: win.helpVisible
        color: "#CC0B0909"
        z: 20

        MouseArea {
            anchors.fill: parent
            onClicked: win.helpVisible = false
        }

        Rectangle {
            anchors.centerIn: parent
            width: 460
            height: helpColumn.implicitHeight + 48
            radius: Math.min(6, theme.radius)
            color: win.panel
            border.color: win.line

            ColumnLayout {
                id: helpColumn
                anchors.fill: parent
                anchors.margins: 24
                spacing: 10

                Label {
                    text: qsTr("Keyboard")
                    color: win.ink
                    font.pixelSize: 18
                    Layout.bottomMargin: 4
                }

                Repeater {
                    model: [
                        [qsTr("Space"), qsTr("Bypass on and off")],
                        [qsTr("M"), qsTr("Measure the room")],
                        [qsTr("I"), qsTr("Import REW filters")],
                        [qsTr("W"), qsTr("Take filters from a running REW")],
                        [qsTr("Ctrl+S"), qsTr("Presets: save, rename and delete")],
                        [qsTr("S"), qsTr("Show the sound at your seat, or the correction")],
                        [qsTr("L"), qsTr("Show the music live, or the correction")],
                        [qsTr("R"), qsTr("Reset flat")],
                        [qsTr("E"), qsTr("Set up the audio engine")],
                        [qsTr("D"), qsTr("Make Recurve the default output")],
                        [qsTr("?"), qsTr("This list")],
                        [qsTr("Q"), qsTr("Quit")]
                    ].filter(row => Qt.platform.os === "linux" || row[0] !== qsTr("D"))

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12

                        Label {
                            text: modelData[0]
                            color: win.accent
                            font.family: "monospace"
                            font.pixelSize: 12
                            Layout.preferredWidth: 70
                        }
                        Label {
                            text: modelData[1]
                            color: win.ink
                            font.pixelSize: 12
                            Layout.fillWidth: true
                        }
                    }
                }
            }
        }
    }
}
