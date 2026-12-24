import QtQuick

// The room as measured, the target, and what the correction should make of it.
Item {
    id: root

    // "left" or "right", when each has its own correction.
    property string side: "left"
    readonly property int highest: 15
    readonly property int lowest: -21

    Canvas {
        id: canvas
        anchors.fill: parent
        onPaint: root.paint(canvas)
    }

    Connections {
        target: measurer
        function onResultChanged() { canvas.requestPaint() }
    }

    onSideChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()

    function paint(c) {
        var ctx = c.getContext("2d")
        var w = c.width, h = c.height
        if (w < 40 || h < 40)
            return
        var left = 38, right = 14, top = 26, bottom = 22
        var plotW = w - left - right, plotH = h - top - bottom
        function xFor(f) { return left + (Math.log(f / 20) / Math.log(1000)) * plotW }
        function yFor(db) {
            var v = Math.max(root.lowest, Math.min(root.highest, db))
            return top + (root.highest - v) / (root.highest - root.lowest) * plotH
        }

        ctx.clearRect(0, 0, w, h)
        ctx.fillStyle = "#151212"
        ctx.fillRect(0, 0, w, h)
        ctx.font = "11px sans-serif"
        ctx.textAlign = "right"
        ctx.textBaseline = "middle"
        for (var db = -18; db <= 12; db += 6) {
            ctx.beginPath()
            ctx.strokeStyle = db === 0 ? "#3B3432" : "#241F1E"
            ctx.lineWidth = 1
            ctx.moveTo(left, yFor(db))
            ctx.lineTo(w - right, yFor(db))
            ctx.stroke()
            ctx.fillStyle = "#776D66"
            ctx.fillText((db > 0 ? "+" : "") + db, left - 6, yFor(db))
        }
        var ticks = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000]
        ctx.textAlign = "center"
        ctx.textBaseline = "top"
        for (var i = 0; i < ticks.length; i++) {
            ctx.fillStyle = "#776D66"
            ctx.fillText(ticks[i] >= 1000 ? ticks[i] / 1000 + "k" : "" + ticks[i], xFor(ticks[i]), h - bottom + 6)
        }

        var curves = measurer.result.curves
        var result = curves ? (curves.both ? curves.both : curves[root.side]) : undefined
        if (!result) {
            ctx.fillStyle = "#776D66"
            ctx.font = "13px sans-serif"
            ctx.textBaseline = "middle"
            ctx.fillText(qsTr("Your room's curve appears here after the first position."), left + plotW / 2, top + plotH / 2)
            return
        }

        // The points sit 24 to the octave, from 20 Hz.
        function draw(values, colour, width) {
            ctx.beginPath()
            for (var n = 0; n < values.length; n++) {
                var x = xFor(20 * Math.pow(2, n / 24))
                if (n === 0)
                    ctx.moveTo(x, yFor(values[n]))
                else
                    ctx.lineTo(x, yFor(values[n]))
            }
            ctx.strokeStyle = colour
            ctx.lineWidth = width
            ctx.stroke()
        }
        var lines = [[result.measured, "#8A7F78", 1.5, qsTr("Now")],
                     [result.wanted, "#D8B77F", 1.2, qsTr("Target")]]
        if (measurer.result.ok)
            lines.push([result.corrected, "" + theme.accent, 2.2, qsTr("Corrected (predicted)")])
        var at = left
        for (var k = 0; k < lines.length; k++) {
            draw(lines[k][0], lines[k][1], lines[k][2])
            ctx.textAlign = "left"
            ctx.textBaseline = "middle"
            ctx.font = "11px sans-serif"
            ctx.fillStyle = lines[k][1]
            ctx.fillRect(at, 11, 14, 3)
            ctx.fillStyle = "#E5DCCC"
            ctx.fillText(lines[k][3], at + 20, 13)
            at += 40 + ctx.measureText(lines[k][3]).width
        }
    }
}
