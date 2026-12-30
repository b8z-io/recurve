import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A few options side by side, one of them chosen.
Row {
    id: choice

    property var options: [] // [key, label] pairs
    property string chosen
    property real sides: 12
    signal picked(string key)

    spacing: 2

    Repeater {
        model: choice.options

        AbstractButton {
            id: option
            required property var modelData
            readonly property bool on: choice.chosen === modelData[0]

            objectName: "choice-" + modelData[0]
            leftPadding: choice.sides
            rightPadding: choice.sides
            topPadding: 6
            bottomPadding: 6
            text: modelData[1]
            onClicked: choice.picked(modelData[0])

            contentItem: Label {
                text: option.text
                font.pixelSize: 12
                font.bold: option.on
                color: option.on ? "#121010" : "#E5DCCC"
            }
            background: Rectangle {
                radius: Math.min(4, theme.radius)
                color: option.on ? theme.accent : option.hovered ? "#3B3432" : "#2A2321"
                border.width: option.visualFocus ? 1 : 0
                border.color: "#E5DCCC"
            }
        }
    }
}
