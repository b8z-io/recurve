import QtQuick

// The music as bars of lights, like an old graphic equaliser.
Item {
    id: root

    readonly property int steps: 22
    readonly property real plotTop: 10
    readonly property real plotBottom: height - 24
    readonly property real stepHeight: (plotBottom - plotTop) / steps
    readonly property real slot: (width - 28) / Math.max(1, analyser.notes.length)

    function colourAt(step) { return step >= steps - 3 ? "#E07A5F" : step >= steps - 8 ? "#F2CC8F" : "#81B29A" }

    // Every light on, painted once. Shades over them do the moving.
    Canvas {
        id: lights
        anchors.fill: parent
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            var ctx = getContext("2d")
            ctx.fillStyle = "#151212"
            ctx.fillRect(0, 0, width, height)
            var notes = analyser.notes
            ctx.font = "11px sans-serif"
            ctx.textAlign = "center"
            ctx.textBaseline = "top"
            for (var b = 0; b < notes.length; b++) {
                var x = 14 + b * root.slot
                for (var s = 0; s < root.steps; s++) {
                    ctx.fillStyle = root.colourAt(s)
                    ctx.fillRect(x + 1.5, root.plotBottom - (s + 1) * root.stepHeight + 1, root.slot - 3, root.stepHeight - 2)
                }
                if (b % 3 === 2) { // 31, 63, 125 and so on up
                    var hz = [31, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000][(b - 2) / 3]
                    ctx.fillStyle = "#776D66"
                    ctx.fillText(hz >= 1000 ? hz / 1000 + "k" : hz, x + root.slot / 2, root.plotBottom + 7)
                }
            }
        }
    }

    Repeater {
        model: analyser.notes.length

        Item {
            required property int index
            readonly property int lit: Math.round((analyser.levels[index] || 0) * root.steps)
            readonly property int peak: Math.round((analyser.peaks[index] || 0) * root.steps)

            x: 14 + index * root.slot
            y: root.plotTop
            width: root.slot
            height: root.plotBottom - root.plotTop

            Rectangle {
                width: parent.width
                height: (root.steps - parent.lit) * root.stepHeight
                color: "#151212"
                opacity: 0.88
            }
            Rectangle {
                visible: parent.peak > 0
                x: 1.5
                y: (root.steps - parent.peak) * root.stepHeight + 1
                width: parent.width - 3
                height: root.stepHeight - 2
                color: root.colourAt(parent.peak - 1)
            }
        }
    }

    Text {
        anchors.centerIn: parent
        visible: !analyser.playing
        text: qsTr("Play some music")
        color: "#9C9188"
        font.pixelSize: 13
    }
}
