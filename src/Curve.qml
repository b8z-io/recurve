import QtQuick

// The response across 20 Hz .. 20 kHz, plus a handle for every audible band.
Item {
    id: root

    property int range: 18

    Canvas {
        id: canvas
        anchors.fill: parent
        onPaint: root.paint(canvas)
    }

    Connections {
        target: backend
        function onRevisionChanged() { canvas.requestPaint() }
    }

    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()

    function paint(c) {
        var ctx = c.getContext("2d")
        var w = c.width, h = c.height
        if (w < 40 || h < 40)
            return

        var left = 38, right = 14, top = 14, bottom = 24
        var plotW = w - left - right
        var plotH = h - top - bottom
        var accent = theme.accent
        var dim = "#776D66"
        var grid = "#241F1E"
        var strong = "#3B3432"

        function xFor(f) { return left + (Math.log(f / 20) / Math.log(1000)) * plotW }
        function yFor(db) { return top + (root.range - db) / (2 * root.range) * plotH }

        ctx.clearRect(0, 0, w, h)
        ctx.fillStyle = "#151212"
        ctx.fillRect(0, 0, w, h)

        // Decibels, every 6 dB.
        ctx.font = "11px sans-serif"
        ctx.textAlign = "right"
        ctx.textBaseline = "middle"
        for (var db = -root.range; db <= root.range; db += 6) {
            ctx.beginPath()
            ctx.strokeStyle = db === 0 ? strong : grid
            ctx.lineWidth = db === 0 ? 1.4 : 1
            ctx.moveTo(left, yFor(db))
            ctx.lineTo(w - right, yFor(db))
            ctx.stroke()
            ctx.fillStyle = db === 0 ? dim : "#5C5450"
            ctx.fillText((db > 0 ? "+" : "") + db, left - 6, yFor(db))
        }

        // The decades a room correction is read in.
        var ticks = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000]
        ctx.textAlign = "center"
        ctx.textBaseline = "top"
        for (var i = 0; i < ticks.length; i++) {
            var f = ticks[i]
            var x = xFor(f)
            ctx.beginPath()
            ctx.strokeStyle = grid
            ctx.lineWidth = 1
            ctx.moveTo(x, top)
            ctx.lineTo(x, h - bottom)
            ctx.stroke()
            var label = f >= 1000 ? (f / 1000) + "k" : "" + f
            ctx.fillStyle = "#5C5450"
            ctx.fillText(label, x, h - bottom + 7)
        }

        var values = backend.curve(280)
        if (values.length > 1) {
            // Shade the boost above the line and the cut below it lightly,
            // then stroke the curve itself.
            ctx.beginPath()
            ctx.moveTo(left, yFor(0))
            for (var v = 0; v < values.length; v++) {
                var vx = left + (v / (values.length - 1)) * plotW
                ctx.lineTo(vx, yFor(values[v]))
            }
            ctx.lineTo(w - right, yFor(0))
            ctx.closePath()
            ctx.globalAlpha = 0.16
            ctx.fillStyle = accent
            ctx.fill()
            ctx.globalAlpha = 1.0

            ctx.beginPath()
            for (var s = 0; s < values.length; s++) {
                var sx = left + (s / (values.length - 1)) * plotW
                var sy = yFor(values[s])
                if (s === 0)
                    ctx.moveTo(sx, sy)
                else
                    ctx.lineTo(sx, sy)
            }
            ctx.strokeStyle = accent
            ctx.lineWidth = 2
            ctx.stroke()
        }

        // The other speaker, faintly, when the two differ.
        var others = backend.otherCurve(280)
        if (others.length > 1) {
            ctx.beginPath()
            for (var o = 0; o < others.length; o++) {
                var ox = left + (o / (others.length - 1)) * plotW
                if (o === 0)
                    ctx.moveTo(ox, yFor(others[o]))
                else
                    ctx.lineTo(ox, yFor(others[o]))
            }
            ctx.strokeStyle = "#8A7F78"
            ctx.lineWidth = 1.2
            ctx.stroke()
        }

        // A handle per audible band, at the band's own frequency.
        var marks = backend.bandMarks()
        for (var m = 0; m < marks.length; m++) {
            var mark = marks[m]
            var mx = xFor(mark.freq)
            var my = yFor(mark.y)
            ctx.beginPath()
            ctx.arc(mx, my, 4.5, 0, Math.PI * 2)
            ctx.fillStyle = accent
            ctx.fill()
            ctx.strokeStyle = "#151212"
            ctx.lineWidth = 1.5
            ctx.stroke()

            ctx.fillStyle = dim
            ctx.font = "10px sans-serif"
            ctx.textAlign = "center"
            ctx.textBaseline = "bottom"
            ctx.fillText("" + mark.index, mx, my - 6)
        }
    }
}
