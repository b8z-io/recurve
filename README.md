# eqOmarchy

**System-wide parametric room correction for PipeWire, fed straight from Room EQ Wizard.**

![eqOmarchy](assets/screenshot.png)

eqOmarchy is what eqMac does on macOS — correction filters from Room EQ Wizard
applied to everything the machine plays — but built the Omarchy way: a Qt Quick
window, PipeWire underneath, one binary, and a launcher entry.

It is not a port of eqMac's code. eqMac is Swift on AVAudioEngine with its own
kernel driver; this runs the filters inside PipeWire's filter-chain and retunes
them live, so nothing restarts and nothing glitches while you drag a value.

## What it does

- **16 parametric bands**, each a peak, low shelf or high shelf.
- **Imports REW directly**: *Export filter settings as text* (and AutoEQ's
  `ParametricEQ.txt`, and `Biquad`-style config lines). Shelf slope `S` is
  converted to Q the way REW means it.
- **Preamp** from the file is applied, so a boost-heavy correction cannot
  clip before it reaches your DAC.
- **Live curve**: the window draws the same RBJ magnitude response the filters
  run, with a handle on every audible band.
- **Presets** as plain JSON in `~/.config/eqomarchy/presets/`.
- **Runs in the background**: the EQ is a PipeWire sink, so audio is corrected
  whether this window is open or not.

## Install

```sh
git clone https://github.com/b8z-io/eqomarchy
cd eqomarchy
./bin/install          # makepkg -fsi: binary, launcher, icon, PipeWire sink
```

`makepkg -i` needs your password for pacman. Then either reboot, or:

```sh
systemctl --user restart pipewire     # the app offers this too, or press E
```

Open **eqOmarchy** from the launcher (`Super + Space`). Press **Use eqOmarchy**
(or `D`) so everything plays through the equalizer.

## REW workflow

1. Measure, then in REW open **EQ** and let it generate its filters.
2. **Export filter settings as text**.
3. In eqOmarchy press **I**, or drag the file onto the window.
4. Set the preamp so the loudest point of the curve sits at or below 0 dB,
   then **Ctrl+S** to keep it as a preset.

The repository ships `REW Harman 13 Sep`, the correction this app was written
for: a 10-band office measurement with a −5 dB preamp. A fresh install starts
on it; **Flat** clears everything.

## Keys

| Key | Action |
| --- | --- |
| `Space` | Bypass on and off |
| `I` | Import REW filters |
| `Ctrl+S` | Save the current bands as a preset |
| `R` | Reset flat |
| `E` | Install/restart the audio engine |
| `D` | Make eqOmarchy the default output |
| `?` | Shortcut list |
| `Q` | Quit |

## How it works

`/etc/pipewire/pipewire.conf.d/60-eqomarchy.conf` builds one filter-chain sink
named `eqomarchy.sink`. Every band owns three biquads in series — a low shelf,
a peak and a high shelf — and only the one matching the band's type carries its
gain; the other two sit at 0 dB, which is transparent. That is what lets a band
change type without rebuilding the graph.

The window talks to that node over PipeWire's client API and writes the
`b0ls:Freq`, `b4pk:Gain`, `b15hs:Q` … control ports in batches. A whole curve
change is one parameter update, applied between two audio buffers.

Presets live in `~/.config/eqomarchy/presets/*.json`; the live state is
`~/.config/eqomarchy/state.json`.

## Limits worth knowing

- **16 bands per preset.** REW exports with more are imported down to the first
  16 and the window says how many did not fit.
- **Peak, low shelf and high shelf only.** Low-pass, high-pass, notch and
  all-pass lines are reported and skipped.
- **A PipeWire restart resets the graph to flat** until something pushes a curve
  again; the sink survives, the values do not. Enable the bundled login service
  to restore it automatically:

  ```sh
  systemctl --user enable --now eqomarchy-apply.service
  ```

- If you ever copied the engine config into `~/.config/pipewire/` by hand,
  remove it after installing the package, or the sink is built twice.

## Build and test

```sh
./bin/build      # qmake6 + make, into build/eqomarchy
./bin/test       # biquad, REW parser and preset tests, offscreen
./bin/install    # package and install
```

Requires `qt6-base`, `qt6-declarative`, `qt6-svg`, `pipewire` headers and
`pkgconf`. Tested on Omarchy (Arch) on an M1 MacBook Pro with PipeWire 1.6.

## Credits

Idea and workflow from [eqMac](https://github.com/bitgapp/eqMac) (Apache-2.0).
Theme and translation scaffolding follow
[Omacut](https://github.com/omacom-io/omacut) (MIT). Filter coefficients match
PipeWire's own. See `NOTICE`.

Licensed under Apache-2.0.
