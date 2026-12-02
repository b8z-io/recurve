import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Audio path for the room correction.
//   accent = everything is playing through eqOmarchy's correction
//   normal = the engine is loaded, but the hardware output is in use
//   dim    = the PipeWire sink is not loaded at all
// Left opens the EQ window, right switches between corrected and direct.
BarWidget {
  id: root
  moduleName: "b8z-io.eqomarchy"

  property bool routed: false
  property bool present: false
  property bool bypass: false

  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  function refresh() {
    if (!probe.running)
      probe.running = true
  }

  function openApp() {
    // Focus the open window rather than stacking a second copy. Hyprland 0.56
    // runs its config in Lua, so focus goes through hyprctl eval; the classic
    // dispatcher stays as a fallback for older releases.
    Quickshell.execDetached(["sh", "-c",
      "if hyprctl clients -j 2>/dev/null | grep -q '\"class\": \"eqomarchy\"'; then " +
      "  hyprctl eval 'hl.dispatch(hl.dsp.focus({window=\"class:eqomarchy\"}))' >/dev/null 2>&1 || " +
      "  hyprctl dispatch focuswindow class:eqomarchy >/dev/null 2>&1; " +
      "else " +
      "  eqomarchy >/dev/null 2>&1 & " +
      "fi"])
  }

  function toggleRoute() {
    // Remember what was playing before, so "direct" goes back to that device
    // rather than to whichever sink enumerates first.
    Quickshell.execDetached(["sh", "-c",
      "cur=$(pactl get-default-sink 2>/dev/null); " +
      "if [ \"$cur\" = eqomarchy.sink ]; then " +
      "  prev=$(cat \"$HOME/.cache/eqomarchy/previous-sink\" 2>/dev/null); " +
      "  [ -z \"$prev\" ] && prev=$(pactl list short sinks | awk '$2 != \"eqomarchy.sink\" && $2 !~ /HDMI|DisplayPort/ {print $2; exit}'); " +
      "  [ -z \"$prev\" ] && prev=$(pactl list short sinks | awk '$2 != \"eqomarchy.sink\" && ($5 == \"RUNNING\" || $5 == \"IDLE\") {print $2; exit}'); " +
      "  [ -z \"$prev\" ] && prev=$(pactl list short sinks | awk '$2 != \"eqomarchy.sink\" {print $2; exit}'); " +
      "  [ -n \"$prev\" ] && pactl set-default-sink \"$prev\"; " +
      "else " +
      "  mkdir -p \"$HOME/.cache/eqomarchy\"; " +
      "  printf '%s' \"$cur\" > \"$HOME/.cache/eqomarchy/previous-sink\"; " +
      "  pactl set-default-sink eqomarchy.sink; " +
      "fi"])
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
        root.refresh()
      else
        root.openApp()
    }
  }

  Process {
    id: probe
    command: ["sh", "-c",
      "sink=$(pactl get-default-sink 2>/dev/null); " +
      "present=$(pactl list short sinks 2>/dev/null | awk '$2 == \"eqomarchy.sink\" { found = 1 } END { print found ? 1 : 0 }'); " +
      "routed=0; [ \"$sink\" = eqomarchy.sink ] && routed=1; " +
      "bypass=0; [ -f \"$HOME/.config/eqomarchy/state.json\" ] && grep -q '\"bypass\":true' \"$HOME/.config/eqomarchy/state.json\" && bypass=1; " +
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

  Component.onCompleted: refresh()

  // Handy from a terminal and for testing the bar without a mouse:
  //   omarchy-shell b8z-io.eqomarchy open
  IpcHandler {
    target: root.moduleName

    function open(): void { root.openApp() }
    function toggle(): void { root.toggleRoute() }
    function refreshStatus(): void { root.refresh() }
  }
}
