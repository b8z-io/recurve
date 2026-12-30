import QtQuick
import QtQuick.Controls

// A numeric text field with decimals. Qt's SpinBox rounds to integers here,
// and room correction needs 31.6 Hz and -8.33 dB exactly.
TextField {
    id: field

    property real value: 0
    property real from: -1000000
    property real to: 1000000
    property int decimals: 2
    signal edited(real value)

    implicitWidth: 90
    implicitHeight: 32
    horizontalAlignment: TextInput.AlignRight
    selectByMouse: true
    font.pixelSize: 12
    padding: 6
    text: Number(value).toFixed(decimals)

    validator: DoubleValidator {
        bottom: field.from
        top: field.to
        notation: DoubleValidator.StandardNotation
    }

    function commit() {
        var parsed = Number(text.replace(",", "."))
        if (isNaN(parsed)) {
            text = Number(value).toFixed(decimals)
            return
        }
        parsed = Math.max(from, Math.min(to, parsed))
        if (parsed !== value) {
            value = parsed
            edited(parsed)
        }
        // Whoever listens may have held it back.
        text = Number(value).toFixed(decimals)
    }

    onEditingFinished: commit()
    onActiveFocusChanged: if (!activeFocus) commit()
}
