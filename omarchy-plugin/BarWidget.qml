import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Audio path for the room correction.
//   accent = everything is playing through Recurve's correction
//   normal = the engine is loaded, but the hardware output is in use
//   dim    = the PipeWire sink is not loaded at all
// Left opens the EQ window, right switches between corrected and direct.
BarWidget {
  id: root
  moduleName: "b8z-io.recurve"

  property bool routed: false
  property bool present: false
  property bool bypass: false
  // Hardware outputs Recurve can feed: [{ name, description }, ...].
  property var sinks: []
  property string currentOutput: ""
  property bool pendingPick: false

  // The routing helper ships inside the plugin directory, so a plain
  // `omarchy plugin add` is enough; nothing has to be put on PATH first.
  // Qt.resolvedUrl resolves relative to this file wherever it is installed.
  readonly property string helperPath: {
    var u = Qt.resolvedUrl("bin/recurve-output").toString()
    return decodeURIComponent(u.replace(/^file:\/\//, ""))
  }

  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  function refresh() {
    if (!probe.running)
      probe.running = true
  }

  function recurveOutputTarget() {
    return root.currentOutput
  }

  function openApp() {
    // Focus the open window rather than stacking a second copy. Hyprland 0.56
    // runs its config in Lua, so focus goes through hyprctl eval; the classic
    // dispatcher stays as a fallback for older releases.
    Quickshell.execDetached(["sh", "-c",
      "if hyprctl clients -j 2>/dev/null | grep -q '\"class\": \"recurve\"'; then " +
      "  hyprctl eval 'hl.dispatch(hl.dsp.focus({window=\"class:recurve\"}))' >/dev/null 2>&1 || " +
      "  hyprctl dispatch focuswindow class:recurve >/dev/null 2>&1; " +
      "else " +
      "  recurve >/dev/null 2>&1 & " +
      "fi"])
  }

  function toggleRoute() {
    // Remember what was playing before, so "direct" goes back to that device
    // rather than to whichever sink enumerates first.
    Quickshell.execDetached(["sh", "-c",
      "cur=$(pactl get-default-sink 2>/dev/null); " +
      "if [ \"$cur\" = recurve.sink ]; then " +
      "  prev=$(cat \"$HOME/.cache/recurve/previous-sink\" 2>/dev/null); " +
      "  [ -z \"$prev\" ] && prev=$(pactl list short sinks | awk '$2 ~ /^(alsa|bluez)_output\\./ && $2 !~ /HDMI|DisplayPort/ {print $2; exit}'); " +
      "  [ -z \"$prev\" ] && prev=$(pactl list short sinks | awk '$2 ~ /^(alsa|bluez)_output\\./ {print $2; exit}'); " +
      "  [ -n \"$prev\" ] && pactl set-default-sink \"$prev\"; " +
      "else " +
      "  mkdir -p \"$HOME/.cache/recurve\"; " +
      "  printf '%s' \"$cur\" > \"$HOME/.cache/recurve/previous-sink\"; " +
      "  pactl set-default-sink recurve.sink; " +
      "fi"])
    settle.restart()
  }

  // Let Recurve feed any hardware output on the machine, chosen from the same
  // menu the audio panel uses. Each row is the sink's human description with
  // its node name as the subtext, which is the stable value the menu returns.
  function chooseOutput() {
    if (sinks.length === 0) {
      root.pendingPick = true
      listSinks.running = true
      return
    }
    var args = ["omarchy-menu-select", strings.t("menu.chooseOutput")]
    for (var i = 0; i < sinks.length; i++)
      args.push("\t" + sinks[i].description + "\t" + sinks[i].name)
    args.push("--")
    var current = recurveOutputTarget()
    if (current !== "") {
      for (var j = 0; j < sinks.length; j++) {
        if (sinks[j].name === current) {
          args.push("--selected", "\t" + sinks[j].description + "\t" + sinks[j].name)
          break
        }
      }
    }
    // Each row is "\t<description>\t<node-name>". The menu appends one JSON
    // array argument holding the chosen row(s), so the callback receives e.g.
    // '["\tLOXJIE...\talsa_output..."]'. Pull the node name back out of it.
    args.push("--on-change", JSON.stringify(["sh", "-c",
      "row=$(printf '%s' \"$1\" | tr -d '[]\"' | sed 's/\\\\t/\t/g'); " +
      "s=$(printf '%s' \"$row\" | awk -F '\\t' '{print $NF}'); " +
      "[ -z \"$s\" ] && exit 0; " +
      "exec \"" + root.helperPath + "\" route \"$s\"", "recurve-output"]))
    Quickshell.execDetached(args)
    settle.restart()
  }

  function tooltipText() {
    if (!root.present)
      return strings.t("tooltip.missing")
    if (!root.routed)
      return strings.t("tooltip.ready")
    if (root.bypass)
      return strings.t("tooltip.bypassed")
    return strings.t("tooltip.routed")
  }

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    // nf-fa-sliders
    text: String.fromCodePoint(0xF1DE)
    active: root.routed && root.present && !root.bypass
    activeColor: "#8FBF7F"
    // Amber rather than green when the correction is switched off.
    foreground: root.routed && root.bypass
      ? "#D8B77F"
      : (root.bar ? root.bar.barForeground : Commons.Color.foreground)
    dimmed: !root.present
    tooltipText: root.tooltipText()
    onPressed: function (mouseButton) {
      if (mouseButton === Qt.RightButton)
        root.toggleRoute()
      else if (mouseButton === Qt.MiddleButton)
        root.chooseOutput()
      else
        root.openApp()
    }
  }

  Process {
    id: listSinks
    command: ["sh", "-c",
      "cur=$(\"" + root.helperPath + "\" target 2>/dev/null); " +
      "printf 'TARGET\\t%s\\n' \"$cur\"; " +
      "\"" + root.helperPath + "\" list 2>/dev/null | awk -F '\\t' '{ print \"SINK\\t\" $1 \"\\t\" $2 }'"]

    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: {
        var rows = []
        var target = ""
        String(text).trim().split("\n").forEach(function (line) {
          var f = line.split("\t")
          if (f[0] === "TARGET") target = f[1] || ""
          else if (f[0] === "SINK" && f[1]) rows.push({ name: f[1], description: f[2] || f[1] })
        })
        root.sinks = rows
        root.currentOutput = target
        // If the picker was opened before the list was ready, open it now.
        if (root.pendingPick) {
          root.pendingPick = false
          root.chooseOutput()
        }
      }
    }
  }

  Process {
    id: probe
    command: ["sh", "-c",
      "sink=$(pactl get-default-sink 2>/dev/null); " +
      "present=$(pactl list short sinks 2>/dev/null | awk '$2 == \"recurve.sink\" { found = 1 } END { print found ? 1 : 0 }'); " +
      "routed=0; [ \"$sink\" = recurve.sink ] && routed=1; " +
      "bypass=0; [ -f \"$HOME/.config/recurve/state.json\" ] && grep -q '\"bypass\":true' \"$HOME/.config/recurve/state.json\" && bypass=1; " +
      "printf '%s %s %s\\n' \"$routed\" \"$present\" \"$bypass\""]

    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: {
        var parts = String(text).trim().split(/\s+/)
        root.routed = parts[0] === "1"
        root.present = parts[1] === "1"
        root.bypass = parts[2] === "1"
      }
    }
  }

  // Polls gently: a device change is a rare event, and the bar should not run
  // a shell every second.
  Timer {
    interval: 3000
    running: true
    repeat: true
    onTriggered: root.refresh()
  }

  // A just-changed default takes a moment to show up in pactl.
  Timer {
    id: settle
    interval: 600
    onTriggered: root.refresh()
  }

  Component.onCompleted: {
    refresh()
    listSinks.running = true
  }

  // Handy from a terminal and for testing the bar without a mouse:
  //   omarchy-shell b8z-io.recurve open
  IpcHandler {
    target: root.moduleName

    function open(): void { root.openApp() }
    function toggle(): void { root.toggleRoute() }
    function refreshStatus(): void { root.refresh() }
    function pickOutput(): void { root.chooseOutput() }
  }
}
