import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One drum hit, pulled apart: when each part of it reaches the seat, and how
// long the filter makes it wait. `hits` is as the measurer gives it, lowest
// note first and the click last.
Rectangle {
    id: root

    property var hits: []
    property bool lined: false // whether there is a filter to show
    property bool on: true
    // Both, as the two do not change at the same instant.
    readonly property bool filtered: lined && on && click.after !== undefined
    readonly property color ink: "#E5DCCC"
    readonly property color faint: "#9C9188"
    readonly property var click: hits.length ? hits[hits.length - 1] : ({ freq: 0, late: 0, held: 0, after: 0 })
    // The same scale with and without, so that the bars can be compared.
    readonly property real longest: {
        var most = 10
        for (var i = 0; i < hits.length; i++)
            most = Math.max(most, hits[i].late, hits[i].held || 0, hits[i].after || 0)
        return most
    }
    function behind(hit, filtered) { return filtered ? hit.after - click.after : hit.late - click.late }
    readonly property string says: {
        if (hits.length < 2)
            return ""
        var off = Math.round(behind(hits[0], false)), now = Math.round(behind(hits[0], true))
        if (filtered)
            return qsTr("The click waits %1 ms and the deep bass only %2 ms, so the bass lands %3 ms behind it instead of %4.")
                .arg(Math.round(click.held)).arg(Math.round(hits[0].held)).arg(now).arg(off)
        if (off < 2)
            return qsTr("Every part of the hit lands at about the same time.")
        return qsTr("The click lands first, and the deep bass %1 ms after it.").arg(off)
    }

    visible: hits.length > 1
    implicitHeight: inside.implicitHeight + 20
    color: "#151212"

    ColumnLayout {
        id: inside
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 10 }
        spacing: 5

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Label { text: qsTr("One drum hit"); color: root.ink; font.pixelSize: 13 }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: root.says
                color: root.faint
                font.pixelSize: 12
            }
            Choice {
                objectName: "hitChoice"
                visible: root.lined
                options: [["before", qsTr("Without")], ["after", qsTr("With")]]
                chosen: root.on ? "after" : "before"
                onPicked: (key) => root.on = key === "after"
            }
        }

        Repeater {
            model: root.hits

            RowLayout {
                id: row
                required property int index
                required property var modelData
                readonly property real held: root.filtered ? modelData.held || 0 : 0
                readonly property real lands: root.filtered ? modelData.after || 0 : modelData.late
                readonly property int behind: Math.round(root.behind(modelData, root.filtered))

                Layout.fillWidth: true
                spacing: 10

                Label {
                    Layout.preferredWidth: 130
                    text: [qsTr("Deep bass"), qsTr("Punch"), qsTr("Body"), qsTr("Click")][row.modelData.part]
                          + "  " + (row.modelData.freq >= 1000 ? row.modelData.freq / 1000 + " kHz" : row.modelData.freq + " Hz")
                    color: root.ink
                    font.pixelSize: 12
                }
                Item {
                    id: track
                    Layout.fillWidth: true
                    Layout.preferredHeight: 16
                    function x_(ms) { return Math.max(0, ms) / root.longest * (width - 6) }

                    Rectangle { // the wait
                        height: parent.height
                        width: track.x_(row.held)
                        color: "#3B3432"
                        Behavior on width { NumberAnimation { duration: 350; easing.type: Easing.OutCubic } }
                    }
                    Rectangle { // what the speaker and the room add
                        readonly property real from: track.x_(Math.min(row.held, row.lands))
                        x: from
                        height: parent.height
                        width: track.x_(row.lands) - from
                        color: "#8A7F78"
                        Behavior on x { NumberAnimation { duration: 350; easing.type: Easing.OutCubic } }
                        Behavior on width { NumberAnimation { duration: 350; easing.type: Easing.OutCubic } }
                    }
                    Rectangle { // when the click is heard
                        x: track.x_(root.filtered ? root.click.after : root.click.late)
                        y: -3
                        width: 1
                        height: parent.height + 6
                        color: "#D8B77F"
                        Behavior on x { NumberAnimation { duration: 350; easing.type: Easing.OutCubic } }
                    }
                    Rectangle { // when this is heard
                        x: track.x_(row.lands)
                        width: 4
                        height: parent.height
                        color: theme.accent
                        Behavior on x { NumberAnimation { duration: 350; easing.type: Easing.OutCubic } }
                    }
                }
                Label {
                    Layout.preferredWidth: 90
                    horizontalAlignment: Text.AlignRight
                    text: row.index === root.hits.length - 1 ? qsTr("first")
                        : Math.abs(row.behind) < 1 ? qsTr("together")
                        : row.behind > 0 ? qsTr("%1 ms behind").arg(row.behind) : qsTr("%1 ms ahead").arg(-row.behind)
                    color: root.ink
                    font.pixelSize: 12
                }
            }
        }

        Row {
            spacing: 16
            Repeater {
                model: [["#3B3432", qsTr("Held back by Recurve"), root.filtered],
                        ["#8A7F78", qsTr("Late from the speaker and the room"), true],
                        ["" + theme.accent, qsTr("Reaches you"), true]]
                Row {
                    required property var modelData
                    visible: modelData[2]
                    spacing: 6
                    Rectangle { width: 12; height: 8; color: parent.modelData[0]; anchors.verticalCenter: parent.verticalCenter }
                    Label { text: parent.modelData[1]; color: root.faint; font.pixelSize: 11 }
                }
            }
        }
    }
}
