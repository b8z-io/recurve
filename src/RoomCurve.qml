import QtQuick

// The room as measured, the target, and what the correction should make of it.
Item {
    id: root

    // "left" or "right", when each has its own correction.
    property string side: "left"
    // With the correction that is playing now, instead of the suggested one.
    // Then side can also be "both".
    property bool playing: false
    readonly property int highest: 15
    readonly property int lowest: -21

    Canvas {
        id: canvas
        anchors.fill: parent
        onPaint: root.paint(canvas)
    }

    Connections {
        target: measurer
        function onTargetChanged() { canvas.requestPaint() }
        function onResultChanged() { canvas.requestPaint() }
    }

    Connections {
        target: backend
        enabled: root.playing
        function onRevisionChanged() { canvas.requestPaint() }
        function onBypassChanged() { canvas.requestPaint() }
    }

    onSideChanged: canvas.requestPaint()
    onVisibleChanged: canvas.requestPaint()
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
            // On a small screen there is no room for all of them.
            if (plotH > 90 || db % 12 === 0)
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
        var fine = !root.playing && measurer.showFft && curves ? (curves[root.side] || {}).fft || (curves[root.side + "Shared"] || {}).fft : undefined
        var result = curves ? (curves.both ? curves.both : curves[root.side]) : undefined
        if (root.playing) {
            var room = measurer.seat[root.side] || []
            var change = backend.change()
            result = room.length === 0 ? undefined
                                       : { measured: room, wanted: measurer.seat.wanted, corrected: room.map((db, n) => db + change[n]) }
        }
        if (!result) {
            ctx.fillStyle = "#776D66"
            ctx.font = "13px sans-serif"
            ctx.textBaseline = "middle"
            ctx.fillText(root.playing ? qsTr("Measure your room first, then this shows what reaches your seat.")
                                      : qsTr("Your room's curve appears here after the first position."), left + plotW / 2, top + plotH / 2)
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
        // The unsmoothed spectrum, 96 points to the octave.
        if (fine) {
            ctx.beginPath()
            for (var u = 0; u < fine.high.length; u++) {
                if (u === 0)
                    ctx.moveTo(xFor(20), yFor(fine.high[0]))
                else
                    ctx.lineTo(xFor(20 * Math.pow(2, u / 96)), yFor(fine.high[u]))
            }
            for (u = fine.low.length - 1; u >= 0; u--)
                ctx.lineTo(xFor(20 * Math.pow(2, u / 96)), yFor(fine.low[u]))
            ctx.closePath()
            ctx.globalAlpha = 0.45
            ctx.fillStyle = ctx.strokeStyle = "#6E8CA8"
            ctx.lineWidth = 0.8
            ctx.fill()
            ctx.stroke()
            ctx.globalAlpha = 1
        }
        var lines = [[result.measured, "#8A7F78", 1.5, root.playing ? qsTr("Your room alone") : qsTr("Now")],
                     [result.wanted, "#D8B77F", 1.2, qsTr("Target")]]
        if (root.playing || measurer.result.ok)
            lines.push([result.corrected, "" + theme.accent, 2.2, root.playing ? qsTr("With what is playing (predicted)") : qsTr("Corrected (predicted)")])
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

        // The bands that do it, numbered as in the list.
        var marks = root.playing && !backend.bypass ? backend.bandMarks() : []
        for (var m = 0; m < marks.length; m++) {
            var near = Math.max(0, Math.min(result.corrected.length - 1, Math.round(24 * Math.log(marks[m].freq / 20) / Math.LN2)))
            var mx = xFor(marks[m].freq), my = yFor(result.corrected[near])
            ctx.beginPath()
            ctx.arc(mx, my, 4, 0, Math.PI * 2)
            ctx.fillStyle = "" + theme.accent
            ctx.fill()
            ctx.fillStyle = "#8A7F78"
            ctx.font = "10px sans-serif"
            ctx.textAlign = "center"
            ctx.textBaseline = "bottom"
            ctx.fillText("" + marks[m].index, mx, my - 6)
        }
    }
}
