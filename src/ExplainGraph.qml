import QtQuick

// One measurement, drawn seven ways. `view` is "fit", "fft", "decay", "filters",
// "speaker", "timing" or "check".
Item {
    id: root

    property var data_: ({})
    property string view: "fit"
    property bool fine: false // the unsmoothed spectrum behind the curves
    property int chosen: -1 // the filter or hint pointed at in the list

    readonly property bool time: view === "timing"
    // Late bass needs more room than most.
    readonly property real latest: {
        var most = 24
        var late = time && data_ ? data_.late || [] : []
        for (var i = 24; i < late.length; i++) // from 40 Hz
            most = Math.max(most, Math.min(48, Math.ceil(late[i] / 6) * 6))
        return most
    }
    readonly property real highest: time ? latest : view === "filters" ? 9 : view === "fft" || view === "decay" ? 18 : 15
    readonly property real lowest: time ? -6 : view === "filters" ? -18 : view === "fft" || view === "decay" ? -48 : -21
    readonly property real highestHz: view === "decay" ? 500 : 20000
    readonly property var colours: ["#E07A5F", "#81B29A", "#F2CC8F", "#7FB0E0", "#C58BD6", "#E0A15F", "#8FD0C6",
                                    "#D98BA6", "#A9B665", "#9A9CEB", "#D3869B", "#6FC27A", "#E6C35C", "#7DAEA3", "#CFA7E8", "#B8A78E"]

    onData_Changed: canvas.requestPaint()
    onViewChanged: canvas.requestPaint()
    onFineChanged: canvas.requestPaint()
    onChosenChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()

    Canvas {
        id: canvas
        anchors.fill: parent
        onPaint: root.paint(canvas)
    }

    function paint(c) {
        var ctx = c.getContext("2d")
        var w = c.width, h = c.height
        if (w < 60 || h < 60)
            return
        var left = 40, right = 14, top = 34, bottom = 22
        var plotW = w - left - right, plotH = h - top - bottom
        function xFor(f) { return left + (Math.log(f / 20) / Math.log(root.highestHz / 20)) * plotW }
        function yFor(v) {
            var held = Math.max(root.lowest, Math.min(root.highest, v))
            return top + (root.highest - held) / (root.highest - root.lowest) * plotH
        }
        ctx.clearRect(0, 0, w, h)
        ctx.fillStyle = "#151212"
        ctx.fillRect(0, 0, w, h)
        ctx.font = "11px sans-serif"
        ctx.textBaseline = "middle"
        ctx.textAlign = "right"
        var step = 6
        for (var v = Math.ceil(root.lowest / step) * step; v <= root.highest; v += step) {
            ctx.beginPath()
            ctx.strokeStyle = v === 0 ? "#4A413E" : "#241F1E"
            ctx.lineWidth = 1
            ctx.moveTo(left, yFor(v))
            ctx.lineTo(w - right, yFor(v))
            ctx.stroke()
            ctx.fillStyle = "#776D66"
            ctx.fillText((v > 0 ? "+" : "") + v, left - 6, yFor(v))
        }
        ctx.fillText(root.time ? "ms" : "dB", left - 6, top - 12)
        ctx.textAlign = "center"
        ctx.textBaseline = "top"
        var ticks = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000]
        for (var t = 0; t < ticks.length; t++)
            if (ticks[t] <= root.highestHz)
                ctx.fillText(ticks[t] >= 1000 ? ticks[t] / 1000 + "k" : "" + ticks[t], xFor(ticks[t]), h - bottom + 6)

        var d = root.data_ || {}
        function say(text) {
            ctx.fillStyle = "#9C9188"
            ctx.font = "13px sans-serif"
            ctx.textAlign = "center"
            ctx.textBaseline = "middle"
            ctx.fillText(text, left + plotW / 2, top + plotH / 2)
        }
        // The points sit 24 to the octave, from 20 Hz.
        function path(values, from, to) {
            ctx.beginPath()
            var first = true
            for (var n = 0; n < values.length; n++) {
                var f = 20 * Math.pow(2, n / 24)
                if (f < from || f > to)
                    continue
                if (first)
                    ctx.moveTo(xFor(f), yFor(values[n]))
                else
                    ctx.lineTo(xFor(f), yFor(values[n]))
                first = false
            }
        }
        function line(values, colour, width, from, to) {
            path(values, from || 20, to || 20000)
            ctx.strokeStyle = colour
            ctx.lineWidth = width
            ctx.stroke()
        }
        function fill(values, colour, strength) {
            path(values, 20, 20000)
            ctx.lineTo(xFor(20000), yFor(0))
            ctx.lineTo(xFor(20), yFor(0))
            ctx.closePath()
            ctx.globalAlpha = strength
            ctx.fillStyle = colour
            ctx.fill()
            ctx.globalAlpha = 1
        }
        var at = left
        function legend(colour, text) {
            ctx.textAlign = "left"
            ctx.textBaseline = "middle"
            ctx.font = "11px sans-serif"
            ctx.fillStyle = colour
            ctx.fillRect(at, 13, 14, 3)
            ctx.fillStyle = "#E5DCCC"
            ctx.fillText(text, at + 20, 15)
            at += 38 + ctx.measureText(text).width
        }
        function badge(f, y, text, colour, big) {
            var x = xFor(f), r = big ? 11 : 8
            ctx.beginPath()
            ctx.arc(x, y, r, 0, 2 * Math.PI)
            ctx.fillStyle = colour
            ctx.fill()
            ctx.fillStyle = "#121010"
            ctx.font = "bold " + (big ? 12 : 10) + "px sans-serif"
            ctx.textAlign = "center"
            ctx.textBaseline = "middle"
            ctx.fillText(text, x, y + 0.5)
        }

        if (!d.measured) {
            say(qsTr("Measure the room first."))
            return
        }
        // Every bin of the FFT, 96 points to the octave: a line in the bass, and
        // from lowest to highest where many bins share a point.
        function spectrum(low, high, colour, strength) {
            ctx.beginPath()
            for (var n = 0; n < high.length; n++) {
                var x = xFor(20 * Math.pow(2, n / 96))
                if (n === 0)
                    ctx.moveTo(x, yFor(high[n]))
                else
                    ctx.lineTo(x, yFor(high[n]))
            }
            for (n = low.length - 1; n >= 0; n--)
                ctx.lineTo(xFor(20 * Math.pow(2, n / 96)), yFor(low[n]))
            ctx.closePath()
            ctx.globalAlpha = strength
            ctx.fillStyle = ctx.strokeStyle = colour
            ctx.lineWidth = 0.8
            ctx.fill()
            ctx.stroke()
            ctx.globalAlpha = 1
        }
        if (root.view === "fft") {
            if (!d.fft) {
                say(qsTr("These positions are from an older version. Measure again to see their FFT."))
                return
            }
            line(d.noise, "#5B6B7A", 1.2)
            spectrum(d.fft.low, d.fft.high, "#8A7F78", 0.75)
            spectrum(d.fft.lowAfter, d.fft.highAfter, "" + theme.accent, 0.6)
            line(d.wanted, "#D8B77F", 1.2)
            legend("#8A7F78", qsTr("Seat, every detail"))
            legend("" + theme.accent, qsTr("Corrected (predicted)"))
            legend("#D8B77F", qsTr("Target"))
            legend("#5B6B7A", qsTr("Room noise"))
        } else if (root.view === "decay") {
            if (!d.decay) {
                say(qsTr("These positions are from an older version. Measure again to see how they ring."))
                return
            }
            var heat = ["#F6E7B0", "#F2C46D", "#EC9A4E", "#DB6F4A", "#B94F58", "#8E3F66", "#633667", "#40305A"]
            for (var z = 0; z < d.decay.length; z++) {
                path(d.decay[z], 20, 500)
                ctx.lineTo(xFor(500), h - bottom)
                ctx.lineTo(xFor(20), h - bottom)
                ctx.closePath()
                ctx.fillStyle = heat[z % heat.length]
                ctx.globalAlpha = 0.9
                ctx.fill()
                ctx.globalAlpha = 1
            }
            for (z = 0; z < d.decay.length; z++)
                legend(heat[z % heat.length], z === 0 ? qsTr("At once") : qsTr("%1 ms").arg(z * 40))
        } else if (root.view === "fit") {
            if (root.fine && d.fft) {
                spectrum(d.fft.low, d.fft.high, "#6E8CA8", 0.45)
            }
            line(d.measured, "#8A7F78", 1.5)
            line(d.wanted, "#D8B77F", 1.2)
            line(d.corrected, "" + theme.accent, 2.4)
            legend("#8A7F78", qsTr("Room now"))
            legend("#D8B77F", qsTr("Target"))
            legend("" + theme.accent, qsTr("Corrected (predicted)"))
            if (root.fine && d.fft)
                legend("#6E8CA8", qsTr("FFT at the seat"))
            var hints = d.hints || []
            for (var i = 0; i < hints.length; i++) {
                var up = hints[i].kind === "dip" || hints[i].kind === "limit" ? 14 : -14
                badge(hints[i].freq, Math.max(top + 10, Math.min(h - bottom - 10, yFor(hints[i].db) + up)),
                      hints[i].number, colourOf(hints[i].kind), root.chosen === i)
            }
        } else if (root.view === "filters") {
            var parts = d.parts || []
            var sum = []
            for (var p = 0; p < parts.length; p++) {
                var colour = root.colours[p % root.colours.length]
                var lit = root.chosen < 0 || root.chosen === p
                fill(parts[p], colour, lit ? 0.35 : 0.08)
                if (root.chosen === p)
                    line(parts[p], colour, 1.8)
                for (var n = 0; n < parts[p].length; n++)
                    sum[n] = (sum[n] || 0) + parts[p][n]
            }
            line(sum, "" + theme.accent, 2)
            legend("" + theme.accent, qsTr("All filters together"))
            legend(root.colours[0], qsTr("Each filter by itself"))
            var filters = d.filters || []
            for (var k = 0; k < filters.length; k++)
                badge(filters[k].freq, yFor(filters[k].gain) + (filters[k].gain < 0 ? 12 : -12), filters[k].number,
                      root.colours[k % root.colours.length], root.chosen === k)
        } else if (root.view === "speaker") {
            if (!d.speaker) {
                say(qsTr("Measure this speaker up close to see it without the room."))
                return
            }
            ctx.fillStyle = "#1D1917"
            ctx.fillRect(left, top, xFor(300) - left, plotH)
            line(d.speaker, "#8A7F78", 1.6, 300)
            line(d.speakerAfter, "" + theme.accent, 2.2, 300)
            legend("#8A7F78", qsTr("Speaker up close"))
            legend("" + theme.accent, qsTr("Corrected (predicted)"))
            ctx.fillStyle = "#776D66"
            ctx.fillText(qsTr("Below 300 Hz the room takes over"), left + 10, h - bottom - 14)
            if (!d.speakerCorrected)
                ctx.fillText(measurer.leftClose && measurer.rightClose
                             ? qsTr("Not corrected here while Range is on Bass")
                             : qsTr("Not corrected until both speakers are measured up close"), xFor(300) + 10, h - bottom - 14)
        } else if (root.view === "timing") {
            if (!d.late || d.late.length === 0) {
                say(qsTr("These positions are from an older version. Measure again to see their timing."))
                return
            }
            // Bright where all positions agree, and only that can be corrected.
            var steady = d.steady || []
            for (var s = 0; s + 1 < steady.length; s++) {
                var f = 20 * Math.pow(2, s / 24)
                ctx.globalAlpha = Math.max(0, Math.min(1, (steady[s] - 0.65) / 0.25)) * 0.16
                ctx.fillStyle = "#81B29A"
                ctx.fillRect(xFor(f), top, xFor(f * Math.pow(2, 1 / 24)) - xFor(f) + 0.5, plotH)
            }
            ctx.globalAlpha = 1
            line(d.late, "#8A7F78", 1.6)
            legend("#8A7F78", qsTr("Late now"))
            if (d.lateAfter) {
                line(d.lateAfter, "" + theme.accent, 2.2)
                legend("" + theme.accent, qsTr("Lined up (predicted)"))
            }
            legend("#81B29A", qsTr("Same at every position"))
        } else {
            if (!d.checkAfter) {
                say(qsTr("Put the microphone at your seat and press Check it."))
                return
            }
            line(d.checkBefore, "#8A7F78", 1.5)
            line(d.wanted, "#D8B77F", 1.2)
            line(d.checkAfter, "" + theme.accent, 2.4)
            legend("#8A7F78", qsTr("Seat before"))
            legend("#D8B77F", qsTr("Target"))
            legend("" + theme.accent, qsTr("Seat after (measured)"))
        }
    }

    function colourOf(kind) {
        return kind === "boom" ? "#E07A5F" : kind === "dip" ? "#7FB0E0" : kind === "speaker" ? "#F2CC8F" : "#B8A78E"
    }
}
