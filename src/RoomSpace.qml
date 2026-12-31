import QtQuick

// The room as a box to look into, with the ways the sound takes drawn through it.
// Drag to turn it, scroll to come closer, double-click to start over.
Item {
    id: root

    property bool rightSide: false
    property int path: -1 // the one pointed at in the list
    property var mode: [] // a note to show: how often it fits across, along and up
    property real turn: startTurn // radians; 0 looks at the wall behind the speakers
    property real tilt: startTilt // 0 is level, a quarter turn is from above
    property real closer: 1
    readonly property real startTurn: -0.5
    readonly property real startTilt: 0.45
    readonly property var room: measurer.room
    readonly property var paths: (measurer.place[rightSide ? "right" : "left"] || {}).paths || []
    readonly property var colours: ["#7FB0E0", "#E0A15F", "#81B29A", "#C58BD6", "#F2CC8F"]

    readonly property real reach: Math.sqrt(room.width * room.width + room.length * room.length + room.height * room.height) / 2
    readonly property real away: 3.2 * reach // of the eye, from the middle of the room
    // The corners stay inside the view however the room is turned.
    readonly property real scale_: Math.max(1, (Math.min(width, height) / 2 - 14) / (reach * 1.06)) * closer
    // Where the eye is, in the room's metres.
    readonly property var eye: [room.width / 2 - away * Math.sin(turn) * Math.cos(tilt),
                                room.length / 2 + away * Math.cos(turn) * Math.cos(tilt),
                                room.height / 2 + away * Math.sin(tilt)]

    // [x, y, z] in metres to a place in the view, and how near it is.
    function project(p) {
        var x = p[0] - room.width / 2, y = p[1] - room.length / 2, z = p[2] - room.height / 2
        var across = x * Math.cos(turn) + y * Math.sin(turn)
        var back = y * Math.cos(turn) - x * Math.sin(turn)
        var near = back * Math.cos(tilt) + z * Math.sin(tilt)
        var s = scale_ * away / (away - near)
        return [width / 2 + across * s, height / 2 - (z * Math.cos(tilt) - back * Math.sin(tilt)) * s, near]
    }
    function startOver() {
        turn = startTurn
        tilt = startTilt
        closer = 1
    }

    onEyeChanged: canvas.requestPaint()
    onScale_Changed: canvas.requestPaint()
    onRoomChanged: canvas.requestPaint()
    onPathsChanged: canvas.requestPaint()
    onPathChanged: canvas.requestPaint()
    onModeChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()

    Rectangle {
        anchors.fill: parent
        color: "#151212"
    }
    Canvas {
        id: canvas
        anchors.fill: parent
        onPaint: root.paint(canvas)
    }
    Text {
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 8
        text: qsTr("Drag to turn, scroll to come closer, double-click to start over")
        color: "#776D66"
        font.pixelSize: 11
    }
    MouseArea {
        anchors.fill: parent
        property real lastX
        property real lastY
        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
        onPressed: (mouse) => {
            lastX = mouse.x
            lastY = mouse.y
        }
        onPositionChanged: (mouse) => {
            root.turn -= (mouse.x - lastX) * 0.008
            root.tilt = Math.max(-0.2, Math.min(Math.PI / 2, root.tilt + (mouse.y - lastY) * 0.008))
            lastX = mouse.x
            lastY = mouse.y
        }
        onDoubleClicked: root.startOver()
        onWheel: (wheel) => root.closer = Math.max(0.6, Math.min(4, root.closer * Math.pow(1.0015, wheel.angleDelta.y)))
    }

    function paint(c) {
        var ctx = c.getContext("2d")
        ctx.clearRect(0, 0, c.width, c.height)
        if (c.width < 80 || c.height < 80)
            return
        var r = root.room, size = [r.width, r.length, r.height]
        ctx.lineJoin = "round"
        ctx.textAlign = "center"
        ctx.textBaseline = "middle"

        function trace(points, closed) {
            ctx.beginPath()
            for (var i = 0; i < points.length; i++) {
                var at = root.project(points[i])
                if (i === 0)
                    ctx.moveTo(at[0], at[1])
                else
                    ctx.lineTo(at[0], at[1])
            }
            if (closed)
                ctx.closePath()
        }
        // One side of a box: flat along `axis`, at its low or its high end.
        function face(from, to, axis, high) {
            var u = (axis + 1) % 3, v = (axis + 2) % 3
            return [[from, from], [to, from], [to, to], [from, to]].map(function(pick) {
                var p = [0, 0, 0]
                p[axis] = high ? to[axis] : from[axis]
                p[u] = pick[0][u]
                p[v] = pick[1][v]
                return p
            })
        }
        // Whether the eye is on the outer side of it.
        function seen(from, to, axis, high) {
            return high ? root.eye[axis] > to[axis] : root.eye[axis] < from[axis]
        }

        // The walls that face the eye would hide the room, so only their edges are drawn.
        for (var pass = 0; pass < 2; pass++) {
            for (var axis = 0; axis < 3; axis++) {
                for (var high = 0; high < 2; high++) {
                    var near = seen([0, 0, 0], size, axis, high === 1)
                    if (near !== (pass === 0))
                        continue
                    trace(face([0, 0, 0], size, axis, high === 1), true)
                    if (!near) {
                        ctx.fillStyle = axis === 2 ? "#26201E" : "#1E1A18"
                        ctx.fill()
                    }
                    ctx.strokeStyle = near ? "#332D2A" : "#776D66"
                    ctx.lineWidth = near ? 1 : 1.5
                    ctx.stroke()
                }
            }
        }
        // Pressure of the note, on the walls behind: bright where it is loud.
        if (root.mode.length === 3) {
            var steps = 14
            for (axis = 0; axis < 3; axis++) {
                for (high = 0; high < 2; high++) {
                    if (seen([0, 0, 0], size, axis, high === 1))
                        continue
                    var u = (axis + 1) % 3, v = (axis + 2) % 3
                    for (var i = 0; i < steps; i++) {
                        for (var k = 0; k < steps; k++) {
                            var low = [0, 0, 0], top = [0, 0, 0]
                            low[axis] = top[axis] = high ? size[axis] : 0
                            low[u] = size[u] * i / steps
                            top[u] = size[u] * (i + 1) / steps
                            low[v] = size[v] * k / steps
                            top[v] = size[v] * (k + 1) / steps
                            var loud = Math.abs(Math.cos(Math.PI * root.mode[u] * (i + 0.5) / steps)
                                                * Math.cos(Math.PI * root.mode[v] * (k + 0.5) / steps))
                            trace(face(low, top, axis, false), true)
                            ctx.fillStyle = Qt.rgba(0.88, 0.48, 0.37, 0.5 * loud)
                            ctx.fill()
                        }
                    }
                }
            }
        }
        // Which way round it is.
        ctx.fillStyle = "#776D66"
        ctx.font = "11px sans-serif"
        var label = root.project([r.width / 2, 0, r.height - 0.15])
        ctx.fillText(qsTr("front wall"), label[0], label[1])

        // What stands in the room, the furthest first; what is soft has a dashed edge.
        var things = r.things.map(function(thing) {
            var to = [0, 1, 2].map(function(n) { return thing.corner[n] + thing.size[n] })
            var middle = [0, 1, 2].map(function(n) { return thing.corner[n] + thing.size[n] / 2 })
            return {"name": thing.name, "soft": thing.soft, "from": thing.corner, "to": to, "at": root.project(middle)}
        })
        things.sort(function(a, b) { return a.at[2] - b.at[2] })
        for (var t = 0; t < things.length; t++) {
            var thing = things[t]
            ctx.strokeStyle = "#9C9188"
            ctx.lineWidth = 1
            ctx.setLineDash(thing.soft ? [4, 3] : [])
            for (axis = 0; axis < 3; axis++) {
                for (high = 0; high < 2; high++) {
                    if (!seen(thing.from, thing.to, axis, high === 1))
                        continue
                    trace(face(thing.from, thing.to, axis, high === 1), true)
                    ctx.fillStyle = axis === 2 ? "#D94A413D" : axis === 1 ? "#D93B3432" : "#D9312B29"
                    ctx.fill()
                    ctx.stroke()
                }
            }
            ctx.setLineDash([])
            ctx.fillStyle = "#C9BEB2"
            ctx.fillText(thing.name, thing.at[0], thing.at[1])
        }

        function way(points, colour, width_, strength, dots) {
            ctx.globalAlpha = strength
            ctx.strokeStyle = ctx.fillStyle = colour
            ctx.lineWidth = width_
            trace(points, false)
            ctx.stroke()
            for (var n = 1; dots && n < points.length - 1; n++) {
                var at = root.project(points[n])
                ctx.beginPath()
                ctx.arc(at[0], at[1], 4, 0, 2 * Math.PI)
                ctx.fill()
            }
            ctx.globalAlpha = 1
        }
        // How high the speakers and the seat are.
        var speaker = root.rightSide ? r.right : r.left
        ctx.setLineDash([2, 4])
        for (var p of [r.left, r.right, r.seat])
            way([p, [p[0], p[1], 0]], "#776D66", 1, 0.8, false)
        ctx.setLineDash([])
        for (pass = 0; pass < 2; pass++) {
            for (var n = 0; n < root.paths.length; n++) {
                var one = root.paths[n], known = one.echo >= 0
                if ((pass === 1) !== known || n === root.path || (!known && (one.points.length > 3 || one.blocked)))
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

        var marks = [[r.left, qsTr("L"), !root.rightSide], [r.right, qsTr("R"), root.rightSide], [r.seat, "●", true]]
        marks.sort(function(a, b) { return root.project(a[0])[2] - root.project(b[0])[2] })
        for (var m = 0; m < marks.length; m++) {
            var spot = root.project(marks[m][0])
            ctx.beginPath()
            ctx.arc(spot[0], spot[1], 10, 0, 2 * Math.PI)
            ctx.fillStyle = marks[m][2] ? "" + theme.accent : "#5A504B"
            ctx.fill()
            ctx.fillStyle = marks[m][2] ? "#121010" : "#E5DCCC"
            ctx.font = "bold 11px sans-serif"
            ctx.fillText(marks[m][1], spot[0], spot[1] + 0.5)
        }
    }
}
