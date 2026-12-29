import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

RowLayout {
    id: tone

    property string text
    property string hint
    property double gain: 0
    property double low: -9
    property double high: 9
    property string unit: "dB"
    property double step: 0.5
    signal moved(double value)

    Layout.fillWidth: true
    spacing: 8

    Label {
        text: tone.text
        color: win.dim
        font.pixelSize: 12
    }

    Slider {
        id: slider
        Layout.fillWidth: true
        from: tone.low
        to: tone.high
        stepSize: tone.step
        snapMode: Slider.SnapAlways
        onMoved: tone.moved(value)
        ToolTip.visible: hovered && !pressed
        ToolTip.delay: 600
        ToolTip.text: tone.hint

        // Dragging breaks a plain binding on value, so follow gain through one
        // that comes back.
        Binding {
            slider.value: tone.gain
            when: !slider.pressed
        }

        TapHandler { onDoubleTapped: tone.moved(0) }
    }

    Label {
        Layout.preferredWidth: 56
        horizontalAlignment: Text.AlignRight
        text: tone.unit === "dB" ? (tone.gain > 0 ? "+" : "") + tone.gain.toFixed(1) + " dB" : tone.gain.toFixed(0) + " " + tone.unit
        color: win.ink
        font.pixelSize: 12
    }
}
