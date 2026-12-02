# Recurve

**System-wide parametric room correction for PipeWire, fed straight from Room EQ Wizard.**

![Recurve](assets/screenshot.png)

Recurve applies the correction you measure in REW to everything the machine
plays: a PipeWire sink to route audio through, a window to edit the curve, and
a bar widget to switch it on and off.

It is an independent project, not a fork or port. eqMac does this on macOS with
Swift and its own audio driver; Recurve is C++/Qt and runs the filters inside
PipeWire's filter-chain, retuning them live, so nothing restarts and nothing
glitches while you drag a value.

## What it does

- **16 parametric bands**, each a peak, low shelf or high shelf.
- **Imports REW directly**: *Export filter settings as text* (and AutoEQ's
  `ParametricEQ.txt`, and `Biquad`-style config lines). Shelf slope `S` is
  converted to Q the way REW means it.
- **Preamp** from the file is applied, so a boost-heavy correction cannot
  clip before it reaches your DAC.
- **Live curve**: the window draws the same RBJ magnitude response the filters
  run, with a handle on every audible band.
- **Presets** as plain JSON in `~/.config/recurve/presets/`.
- **Runs in the background**: the EQ is a PipeWire sink, so audio is corrected
  whether this window is open or not.

## Install

```sh
git clone https://github.com/b8z-io/recurve
cd recurve
./bin/install          # package, login service, bar widget
```

`makepkg -i` needs your password for pacman. `bin/install` also enables
`recurve-engine.service`, which keeps the saved curve applied at login and
after every PipeWire restart, and installs the bar widget.

Then either reboot, or:

```sh
systemctl --user restart pipewire     # the app offers this too, or press E
```

Open **Recurve** from the launcher (`Super + Space`). Press **Use Recurve**
(or `D`) so everything plays through the equalizer.

## Boot and the bar

Two pieces keep it out of your way:

- **`recurve-engine.service`** (systemd user service) runs
  `recurve --apply --watch` offscreen. It pushes the saved curve as soon as
  the sink exists, and again after PipeWire restarts, so a reboot or a package
  update never leaves you flat.

  ```sh
  systemctl --user status recurve-engine.service
  systemctl --user disable --now recurve-engine.service   # stop doing that
  ```

- **The bar widget** (`b8z-io.recurve`) sits next to the audio icon. Green
  means the correction is live, amber means it is bypassed (the window's
  Space key, remembered in `state.json`), normal means the hardware output is
  direct, and dim means the PipeWire sink is not loaded.
  Left click opens the window, right click switches between corrected and
  direct, middle click refreshes.

  ![Recurve in the Omarchy bar](assets/bar.png)

  ```sh
  omarchy bar move b8z-io.recurve --before omarchy.audio   # reposition
  omarchy bar move b8z-io.recurve --section centerEnd      # or elsewhere
  ```

  The widget lives in `omarchy-plugin/` in this repository and is copied to
  `~/.config/omarchy/plugins/b8z-io.recurve/` by `bin/install`.

## REW workflow

1. Measure, then in REW open **EQ** and let it generate its filters.
2. **Export filter settings as text**.
3. In Recurve press **I**, or drag the file onto the window.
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
| `D` | Make Recurve the default output |
| `?` | Shortcut list |
| `Q` | Quit |

## How it works

`/etc/pipewire/pipewire.conf.d/60-recurve.conf` builds one filter-chain sink
named `recurve.sink`. Every band owns three biquads in series — a low shelf,
a peak and a high shelf — and only the one matching the band's type carries its
gain; the other two sit at 0 dB, which is transparent. That is what lets a band
change type without rebuilding the graph.

The window talks to that node over PipeWire's client API and writes the
`b0ls:Freq`, `b4pk:Gain`, `b15hs:Q` … control ports in batches. A whole curve
change is one parameter update, applied between two audio buffers.

Presets live in `~/.config/recurve/presets/*.json`; the live state is
`~/.config/recurve/state.json`.

## Limits worth knowing

- **16 bands per preset.** REW exports with more are imported down to the first
  16 and the window says how many did not fit.
- **Peak, low shelf and high shelf only.** Low-pass, high-pass, notch and
  all-pass lines are reported and skipped.
- **A PipeWire restart resets the graph to flat** until something pushes a curve
  again; the sink survives, the values do not. Enable the bundled login service
  to restore it automatically:

  ```sh
  systemctl --user enable --now recurve-engine.service
  ```

- If you ever copied the engine config into `~/.config/pipewire/` by hand,
  remove it after installing the package, or the sink is built twice.

## Build and test

```sh
./bin/build      # qmake6 + make, into build/recurve
./bin/test       # biquad, REW parser and preset tests, offscreen
./bin/install    # package and install
```

Requires `qt6-base`, `qt6-declarative`, `qt6-svg`, `pipewire` headers and
`pkgconf`. Tested on Omarchy (Arch) on an M1 MacBook Pro with PipeWire 1.6.

## Credits

The idea of a system-wide, REW-driven equalizer comes from
[eqMac](https://github.com/bitgapp/eqMac) (Apache-2.0); no eqMac code is used.
Theme and translation scaffolding follow
[Omacut](https://github.com/omacom-io/omacut) (MIT). Filter coefficients match
PipeWire's own. See `NOTICE`.

Licensed under MIT.
