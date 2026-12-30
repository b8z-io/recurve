import QtQuick

// The room from above and from the side, with the ways the sound takes from one
// speaker to the seat.
Item {
    id: root

    property bool rightSide: false
    property bool movable: false // speakers and seat can be dragged
    property int path: -1 // the one pointed at in the list
    property var mode: [] // a note to show: how often it fits across, along and up
    readonly property var room: measurer.room
    readonly property var paths: (measurer.place[rightSide ? "right" : "left"] || {}).paths || []
    readonly property var colours: ["#7FB0E0", "#E0A15F", "#81B29A", "#C58BD6", "#F2CC8F"]

    // Both drawings share one scale: the plan, and under it the side with the
    // speakers' wall on the left.
    readonly property real margin: 26
    readonly property real scale_: Math.max(1, Math.min((width - 2 * margin) / Math.max(room.width, room.length),
                                                        (height - 3 * margin) / (room.length + room.height)))
    readonly property real planX: (width - room.width * scale_) / 2
    readonly property real planY: margin
    readonly property real sideX: (width - room.length * scale_) / 2
    readonly property real sideY: planY + room.length * scale_ + margin

    onRoomChanged: canvas.requestPaint()
    onPathsChanged: canvas.requestPaint()
    onPathChanged: canvas.requestPaint()
    onModeChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()

    Canvas {
        id: canvas
        anchors.fill: parent
        onPaint: root.paint(canvas)
    }

    MouseArea {
        anchors.fill: parent
        enabled: root.movable
        hoverEnabled: true
        property string held: ""
        cursorShape: held !== "" || nearest(mouseX, mouseY) !== "" ? Qt.SizeAllCursor : Qt.ArrowCursor
        function above(y) { return y < root.sideY - root.margin / 2 }
        function nearest(x, y) {
            var best = "", closest = 18
            var names = ["seat", "left", "right"]
            for (var i = 0; i < names.length; i++) {
                var p = root.room[names[i]]
                var dx = above(y) ? root.planX + p[0] * root.scale_ - x : root.sideX + p[1] * root.scale_ - x
                var dy = above(y) ? root.planY + p[1] * root.scale_ - y
                                  : root.sideY + (root.room.height - p[2]) * root.scale_ - y
                var away = Math.sqrt(dx * dx + dy * dy)
                if (away < closest) {
                    closest = away
                    best = names[i]
                }
            }
            return best
        }
        property bool fromAbove: true
        onPressed: (mouse) => {
            held = nearest(mouse.x, mouse.y)
            fromAbove = above(mouse.y)
        }
        onReleased: held = ""
        onCanceled: held = ""
        onPositionChanged: (mouse) => {
            if (held === "")
                return
            var next = JSON.parse(JSON.stringify(root.room))
            var p = next[held]
            function round(v) { return Math.round(v * 100) / 100 }
            if (fromAbove) {
                p[0] = round((mouse.x - root.planX) / root.scale_)
                p[1] = round((mouse.y - root.planY) / root.scale_)
            } else {
                p[1] = round((mouse.x - root.sideX) / root.scale_)
                p[2] = round(root.room.height - (mouse.y - root.sideY) / root.scale_)
            }
            measurer.setRoom(JSON.stringify(next))
        }
    }

    function paint(c) {
        var ctx = c.getContext("2d")
        var s = root.scale_, r = root.room
        ctx.clearRect(0, 0, c.width, c.height)
        ctx.fillStyle = "#151212"
        ctx.fillRect(0, 0, c.width, c.height)
        if (c.width < 80 || c.height < 80)
            return
        // [x, y, z] in metres to a place in either drawing.
        function plan(p) { return [root.planX + p[0] * s, root.planY + p[1] * s] }
        function side(p) { return [root.sideX + p[1] * s, root.sideY + (r.height - p[2]) * s] }

        // Pressure of the note: bright where it is loud.
        if (root.mode.length === 3) {
            var steps = 36
            // On whole pixels, or the seams show.
            function tile(x, y, w, h, i, k) {
                var l = Math.round(x + i * w), t = Math.round(y + k * h)
                ctx.fillRect(l, t, Math.round(x + (i + 1) * w) - l, Math.round(y + (k + 1) * h) - t)
            }
            for (var i = 0; i < steps; i++) {
                for (var k = 0; k < steps; k++) {
                    var across = Math.abs(Math.cos(Math.PI * root.mode[0] * (i + 0.5) / steps))
                    var along = Math.abs(Math.cos(Math.PI * root.mode[1] * (k + 0.5) / steps))
                    ctx.fillStyle = Qt.rgba(0.88, 0.48, 0.37, 0.45 * across * along)
                    tile(root.planX, root.planY, r.width * s / steps, r.length * s / steps, i, k)
                    along = Math.abs(Math.cos(Math.PI * root.mode[1] * (i + 0.5) / steps))
                    var up = Math.abs(Math.cos(Math.PI * root.mode[2] * (k + 0.5) / steps))
                    ctx.fillStyle = Qt.rgba(0.88, 0.48, 0.37, 0.45 * along * up)
                    tile(root.sideX, root.sideY, r.length * s / steps, r.height * s / steps, i, k)
                }
            }
        }

        ctx.lineJoin = "round"
        ctx.strokeStyle = "#776D66"
        ctx.lineWidth = 2
        ctx.strokeRect(root.planX, root.planY, r.width * s, r.length * s)
        ctx.strokeRect(root.sideX, root.sideY, r.length * s, r.height * s)
        ctx.fillStyle = "#9C9188"
        ctx.font = "11px sans-serif"
        ctx.textAlign = "center"
        ctx.textBaseline = "middle"
        ctx.fillText(qsTr("From above: the front wall, %1 m").arg(Number(r.width).toFixed(2)), root.planX + r.width * s / 2, root.planY - 12)
        ctx.fillText(qsTr("From the side: front to back, %1 m").arg(Number(r.length).toFixed(2)), root.sideX + r.length * s / 2, root.sideY - 12)

        // What stands in the room; what is soft has a dashed edge.
        for (var t = 0; t < r.things.length; t++) {
            var thing = r.things[t], a = thing.corner
            var far = [a[0] + thing.size[0], a[1] + thing.size[1], a[2] + thing.size[2]]
            ctx.fillStyle = "#3B3432"
            ctx.strokeStyle = "#9C9188"
            ctx.lineWidth = 1
            ctx.setLineDash(thing.soft ? [4, 3] : [])
            var views = [plan, side]
            for (var v = 0; v < 2; v++) {
                var p1 = views[v](a), p2 = views[v](far)
                var x = Math.min(p1[0], p2[0]), y = Math.min(p1[1], p2[1])
                var w = Math.max(3, Math.abs(p2[0] - p1[0])), h = Math.max(3, Math.abs(p2[1] - p1[1]))
                ctx.fillRect(x, y, w, h)
                ctx.strokeRect(x, y, w, h)
                if (v === 0 && w > 40 && h > 14) {
                    ctx.fillStyle = "#9C9188"
                    ctx.fillText(thing.name, x + w / 2, y + h / 2, w - 6)
                    ctx.fillStyle = "#3B3432"
                }
            }
        }
        ctx.setLineDash([])

        function way(points, colour, width_, strength, dots) {
            ctx.globalAlpha = strength
            ctx.strokeStyle = ctx.fillStyle = colour
            ctx.lineWidth = width_
            var views = [plan, side]
            for (var v = 0; v < 2; v++) {
                ctx.beginPath()
                for (var n = 0; n < points.length; n++) {
                    var at = views[v](points[n])
                    if (n === 0)
                        ctx.moveTo(at[0], at[1])
                    else
                        ctx.lineTo(at[0], at[1])
                }
                ctx.stroke()
                for (n = 1; dots && n < points.length - 1; n++) {
                    at = views[v](points[n])
                    ctx.beginPath()
                    ctx.arc(at[0], at[1], 4, 0, 2 * Math.PI)
                    ctx.fill()
                }
            }
            ctx.globalAlpha = 1
        }
        var speaker = root.rightSide ? r.right : r.left
        for (var pass = 0; pass < 2; pass++) {
            for (var n = 0; n < root.paths.length; n++) {
                var one = root.paths[n], known = one.echo >= 0
                if ((pass === 1) !== known || n === root.path || (!known && one.points.length > 3) || (!known && one.blocked))
                    continue
                way(one.points, known ? root.colours[one.echo % root.colours.length] : "#9C9188",
                    known ? 2 : 1, root.path >= 0 ? 0.15 : known ? 0.9 : 0.3, known)
            }
        }
        way([speaker, r.seat], "#E5DCCC", 1.5, 0.8, false)
        if (root.path >= 0 && root.path < root.paths.length) {
            var lit = root.paths[root.path]
            way(lit.points, lit.echo >= 0 ? root.colours[lit.echo % root.colours.length] : "#E07A5F", 3.5, 1, true)
        }

        function mark(p, text, on) {
            var views = [plan, side]
            for (var v = 0; v < 2; v++) {
                var at = views[v](p)
                ctx.beginPath()
                ctx.arc(at[0], at[1], 10, 0, 2 * Math.PI)
                ctx.fillStyle = on ? "" + theme.accent : "#5A504B"
                ctx.fill()
                ctx.fillStyle = on ? "#121010" : "#E5DCCC"
                ctx.font = "bold 11px sans-serif"
                ctx.fillText(text, at[0], at[1] + 0.5)
            }
        }
        // The one in question on top, since from the side they may coincide.
        mark(root.rightSide ? r.left : r.right, root.rightSide ? qsTr("L") : qsTr("R"), false)
        mark(speaker, root.rightSide ? qsTr("R") : qsTr("L"), true)
        mark(r.seat, "●", true)
    }
}
