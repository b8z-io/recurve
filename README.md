# Recurve

**System-wide parametric room correction for PipeWire. Measures your room itself, or takes filters from Room EQ Wizard.**

![Recurve](assets/screenshot.png)

Recurve measures how your speakers sound in your room, works out a correction,
and applies it to everything the machine plays: a PipeWire sink to route audio
through, a window to measure and edit the curve, and a bar widget to switch it
on and off. Filters designed in Room EQ Wizard work too.

It is an independent project, not a fork or port. eqMac does this on macOS with
Swift and its own audio driver; Recurve is C++/Qt and runs the filters inside
PipeWire's filter-chain, retuning them live, so nothing restarts and nothing
glitches while you drag a value.

## What it does

- **Measures your room**: *Measure…* sweeps each speaker, records a measurement
  microphone and works out the bands, for a flat, a warm or a Harman-style
  target. No other software needed.
- **Corrects the speakers too**: a sweep up close separates drivers and cabinet
  from the room, and evens them out up to 15 kHz.
- **Corrects time as well as tone**: left with right, and lows with highs.
- **Explains itself**: what the room does, what every filter is for, the raw
  FFT, how long each note rings, the strongest echoes, and a measured check.
- **Knows your room**: type in its sizes, add what stands in it, and it says
  which surface each echo came off and which walls hold the bass.
- **16 parametric bands**, each a peak, low shelf or high shelf.
- **Left and right apart**: each speaker can have its own 16 bands, or both
  share one set.
- **Imports REW directly**: *Export filter settings as text* (and AutoEQ's
  `ParametricEQ.txt`, and `Biquad`-style config lines). Shelf slope `S` is
  converted to Q the way REW means it.
- **Reads a running REW**: *From REW…* lists what REW has measured and imports
  the EQ filters of the one you pick, no file in between.
- **Preamp** is set for you by a measurement, and read from an imported file, so
  boosts do not clip before they reach your DAC.
- **Bass and treble sliders** on top of the correction, and a peak readout that
  warns when the curve could clip.
- **At your seat**: press `S` to see your room as measured, the target, and what
  the correction that is playing should make of it, moving with the sliders.
- **Late bass**: a subwoofer or a room that delays the lowest notes is heard at
  every position, named, and evened out by holding back the rest.
- **Live bars**: press `L` to watch the music in 31 third-octave bars, like an
  old graphic equaliser. It only listens, and only while it is on screen.
- **Live curve**: the window draws the same RBJ magnitude response the filters
  run, with a handle on every audible band.
- **Presets** you can name, rename and delete, as plain JSON in
  `~/.config/recurve/presets/`.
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
(or `D`) so everything plays through the equalizer, then `M` to measure your
room.

## Debian, Ubuntu and Raspberry Pi (preview)

For Debian 13, Ubuntu 26.04 and 64-bit Raspberry Pi OS based on Debian 13, on
Intel, AMD and ARM. Build the package with `./bin/deb`, or take it from the
latest run of *Build* under *Actions*, then:

```sh
sudo apt install ./recurve_*.deb
systemctl --user restart pipewire
systemctl --user enable --now recurve-engine
```

**Timing** needs PipeWire 1.6, which Debian 13 has in
[backports](https://backports.debian.org/Instructions/):

```sh
sudo apt install -t trixie-backports pipewire wireplumber
```

## Windows 10 and 11 (preview)

On Windows, Recurve plays its correction through
[Equalizer APO](https://sourceforge.net/projects/equalizerapo/), a free engine
that runs inside Windows' own audio. The installer brings both.

1. Run `Recurve-…-Setup.exe`. Windows may say it does not know the publisher:
   choose **More info**, then **Run anyway**.
2. Equalizer APO's installer opens next. When it shows a list of devices, tick
   the output you listen to (your DAC) and press **OK**.
3. Restart Windows, open **Recurve** and press **Use Recurve**.

Measuring works as described below. Sweeps go straight to the DAC, past the
correction, at the volume Windows is set to. If Windows blocks the microphone,
allow desktop apps under *Settings → Privacy → Microphone*.

- Programs that take the DAC for themselves (ASIO, or exclusive mode in some
  music players) also bypass the correction.
- If Equalizer APO was already in use, by you or by Peace, Recurve asks first
  and keeps a copy of the old settings.
- Bluetooth outputs can be corrected but not measured.
- Uninstalling Recurve stops its correction. Equalizer APO stays, and has its
  own uninstaller.
- 64-bit Intel and AMD PCs only.

There is no bar widget or tray icon on Windows. The correction keeps playing
with the window closed.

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
  direct, middle click picks the output.

  ![Recurve in the Omarchy bar](assets/bar.png)

  ```sh
  omarchy bar move b8z-io.recurve --before omarchy.audio   # reposition
  omarchy bar move b8z-io.recurve --section centerEnd      # or elsewhere
  ```

  The widget lives in `omarchy-plugin/` in this repository and is copied to
  `~/.config/omarchy/plugins/b8z-io.recurve/` by `bin/install`.

## Measuring with Recurve

You need a USB measurement microphone and its calibration file. Known to work
are the miniDSP **UMIK-1** and the Dayton Audio **OmniMic V2**, whose `.omn` file
loads as it is. Recurve remembers a file for each microphone.

1. Pause all music and press `M`. Choose the speakers and the microphone, and
   load the calibration file.
2. Optional, and worth it: with the microphone 50 cm in front of each speaker,
   press **Measure left** and **Measure right**. That shows the speakers without
   the room.
3. Put the microphone where your head normally is and press **Measure**. Repeat
   at four more places around your seat.
4. Choose a target, put the microphone back at the seat and press **Check it**
   to hear and measure the result.
5. Press **Use this**. It is saved as a new preset, named by the date and time;
   the ones you have are left alone. **Presets…** renames and deletes them.

**[Measuring, timing and the graphs, explained](docs/measuring.md)** has the
whole process, what every control does, how the timing correction works and how
to read each graph.

[![How a room rings, in Explain](assets/measuring/decay.png)](docs/measuring.md)

## Using REW instead

You do not need REW, but if you already use it, or want its deeper analysis,
[Room EQ Wizard](https://www.roomeqwizard.com/) can do the measuring and design
the filters, and Recurve applies them. The first loop takes about twenty
minutes. Filters from REW apply to both speakers alike.

**You need**

- REW, free, on any machine — it runs on macOS, Windows and Linux.
- A measurement microphone. The miniDSP **UMIK-1** is the usual choice: USB, so
  no interface or phantom power, and it ships with a calibration file for its
  own serial number.
- The speakers playing at the volume you actually listen at.

**1. Measure the room**

1. Put the mic where your head is — ear height, at the listening position. If
   it points at the ceiling use the `90°` calibration file; if it points at the
   speakers use the `0°` one.
2. REW → **Preferences → Calibration** → load the UMIK-1 file that matches the
   serial number printed on the microphone.
3. Take the correction out of the path first: press `Space` in Recurve, or
   right-click the bar icon to go direct. You are measuring the room, not the
   equalizer.
4. **Preferences → Soundcard**: output to the DAC, input to the UMIK-1, both at
   48 kHz.
5. Open the **SPL meter** and set the playback level so the sweep sits around
   75 dB SPL at the listening position.
6. **Measure** a 20 Hz–20 kHz sweep. Three or four sweeps averaged is plenty in
   a quiet room; the average drops the one-off chair creak.

**2. Design the correction**

1. Open **EQ** in REW. Use the **Generic** equaliser — that is the parametric
   PK / LS / HS set Recurve speaks — and choose a target: flat, or a house
   curve such as the Harman one if you like a little low-end lift.
2. Limit the range to what the speakers can actually do (say 30 Hz–16 kHz) and
   keep **maximum boost** low, 0–6 dB. Cutting peaks works; boosting a null
   mostly makes the amplifier work harder.
3. **Match target** / **Auto EQ** places the filters; nudge them by hand if you
   want. REW draws the predicted response as you go.
4. **Export filter settings as text**.

**3. Apply it**

Drag the file onto Recurve, or press `I`. Bands, frequencies, gains, Q and the
preamp come across, and the curve on screen is the curve that is running.

Or skip the file: with REW 5.40 or later, press `W` (*From REW…*), pick the
measurement and **Import**. Recurve starts REW with its API on, or connects to
one that is already running with the API enabled in its preferences. REW's API
reports no preamp, so Recurve sets one that keeps the curve at or below 0 dB.

On Arch, REW 5.40 is `roomeqwizard-beta` in the AUR, for x86_64 and aarch64, and
it runs on Java 17 (`jre17-openjdk`). REW is free but closed source and may not
be redistributed, so Recurve does not include it.

If the export has no preamp line, lower **Preamp** until the highest point of
the curve sits at or below 0 dB — that is what stops a boost clipping before it
reaches the DAC. `Ctrl+S`, or **Presets…**, keeps the result as a preset.

## The bundled preset

The repository ships `REW Harman 13 Sep`, the correction this app was written
for: a 10-band office measurement with a −5 dB preamp. A fresh install starts
on it; **Flat** clears everything.

## Keys

| Key | Action |
| --- | --- |
| `Space` | Bypass on and off |
| `M` | Measure the room |
| `I` | Import REW filters |
| `W` | Take filters from a running REW |
| `Ctrl+S` | Presets: save, rename and delete |
| `S` | At your seat, or the correction |
| `L` | Live bars, or the correction |
| `R` | Reset flat |
| `E` | Install/restart the audio engine |
| `D` | Make Recurve the default output |
| `?` | Shortcut list |
| `Q` | Quit |

## How it works

`/etc/pipewire/pipewire.conf.d/60-recurve.conf` builds one filter-chain sink
named `recurve.sink`, with a separate chain for each speaker. Every band owns
three biquads in series — a low shelf, a peak and a high shelf — and only the
one matching the band's type carries its gain; the other two sit at 0 dB, which
is transparent. That is what lets a band change type without rebuilding the
graph.

The window talks to that node over PipeWire's client API and writes the
`b0ls:Freq`, `b4pk:Gain`, `b15hs:Q` … control ports in batches, and `r0ls:Freq`
… for the right speaker. A whole curve change is one parameter update, applied
between two audio buffers.

A measurement plays a logarithmic sine sweep straight to the hardware output,
never louder than −12 dBFS, and divides the recording by it to get the impulse
response. The positions are averaged, and the bands are fitted to the target up
to 500 Hz, or to a flat speaker above that when it was measured up close.

Time is corrected by a filter that changes no level: 8192 taps at 48 kHz, 20 ms
long before its peak. On Linux it is loaded, with the delays, into `recurve.out`
while it plays, which needs PipeWire 1.6; on Windows it is a `Convolution` in
Equalizer APO. Its files are in `~/.local/share/recurve/`, and in Equalizer APO's
config folder. See [the explanation](docs/measuring.md#timing).

Presets live in `~/.config/recurve/presets/*.json`, with a `right` list when the
speakers differ; the live state is `~/.config/recurve/state.json`, and the
measurements are `~/.config/recurve/measurement.json`, with the impulse responses
beside it.

### Upgrading to 0.4

The engine config gained the second chain in 0.4, and PipeWire only reads it as
it starts. After upgrading, run `systemctl --user restart pipewire` or press
`E`. Until then the left bands play on both speakers, and the window says so.

## Limits worth knowing

- **16 bands per speaker.** REW exports with more are imported down to the first
  16 and the window says how many did not fit.
- **Peak, low shelf and high shelf only.** Low-pass, high-pass, notch and
  all-pass lines are reported and skipped.
- **EQ cannot fill a cancellation.** A deep, narrow dip in the measurement comes
  from the room or the speakers' placement; moving things helps, boosting does
  not.
- **A PipeWire restart resets the graph to flat** until something pushes a curve
  again; the sink survives, the values do not. Enable the bundled login service
  to restore it automatically:

  ```sh
  systemctl --user enable --now recurve-engine.service
  ```

- If you ever copied the engine config into `~/.config/pipewire/` by hand,
  remove it after installing the package, or the sink is built twice.

## Removal

```sh
systemctl --user disable --now recurve-engine.service
sudo pacman -R recurve
rm -rf ~/.config/recurve
```

That removes the binary, the PipeWire sink, the service, your presets and your
measurements. The
bar widget is separate: `omarchy plugin remove b8z-io.recurve`.

## Build and test

Every push builds and tests Recurve for Windows, Arch (Omarchy) and Debian, for
Intel, AMD and ARM. Only when all of them succeed does the run offer
**Recurve-all**, with every installer at one version. A tag such as `v0.7.0`
also drafts a release from it. `./bin/version 0.7.0` sets the version everywhere.


```sh
./bin/build      # qmake6 + make, into build/recurve
./bin/test       # all tests: offscreen, and silent (sweeps use a simulated room)
RECURVE_REW_LIVE=/usr/bin/roomeqwizard-beta ./bin/test   # also against a real REW
./bin/install    # package and install
```

Requires `qt6-base`, `qt6-declarative`, `qt6-svg`, `pipewire` headers and
`pkgconf`. Tested on Omarchy (Arch) on an M1 MacBook Pro with PipeWire 1.6.

## The rig this was built on

Recurve was written for one small, awkward office, and the difference it makes
there is why the project exists. The chain is deliberately unfashionable, and
the hi-fi is all second-hand:

- **MacBook Pro (M1)** running Omarchy on Asahi Linux
- **Loxjie D30** USB DAC
- **Rotel RA-820BX4** integrated amplifier, 1991
- **TDL RTL 2** transmission-line floorstanders, stacked with a pair of
  **Q Acoustics 2030i**
- a small, complex room with almost no treatment

None of it is modern and the room is not kind. With the correction in, the A/B
is not subtle: bypass it and the bottom end collapses into a boom around the
desk; switch it back and the speakers step out of the way of the music.

<p>
  <img src="assets/rig/rotel-820bx4.jpg" width="430" alt="Rotel RA-820BX4">
  <img src="assets/rig/rotel-plug.jpg" width="290" alt="The original plug, with thirty-year-old tape">
</p>
<p>
  <img src="assets/rig/speakers.jpg" width="430" alt="TDL RTL 2 and Q Acoustics 2030i, stacked">
</p>

### The amplifier

The Rotel is not really a component, it is a piece of my history. My dad bought
it for me around the time I finished at the University of Sheffield, over
thirty years ago. The RA-820BX4 was not hugely powerful, but it was properly
audiophile for the time. When I moved to a surround system I sold it to a
friend.

Years later I found the same model on eBay: refurbished and serviced, the main
power capacitors, secondary filter capacitors, coupling capacitors and every
other capacitor on the main board replaced with modern 105 °C
Nichicon/Nippon-Chemicon/Panasonic parts, and the bias set to factory spec. It
looked like a bargain, so I bought it.

It arrived, and it was my original amplifier. My handwriting was on the plug.
There were still bits of brown packing tape on the power cable, from a house
move thirty years earlier.

It is still driving the TDL RTL 2s I bought at the same time. The veneer needs
redoing; everything else works.

When my dad died I found the original box in his garage, serial number
matching the amplifier's. It is never leaving my possession again.

## Support

Recurve is free, MIT, and collects nothing. If it earns a place in your signal
chain, you can [buy me a coffee](https://buymeacoffee.com/batesyboy).

Everything else — YouTube, Instagram, Mastodon, Bluesky, Reddit, X and the
rest — is at [socials.batesyboy.com](https://socials.batesyboy.com). The code
lives under [b8z-io](https://github.com/b8z-io) on GitHub.

## Credits

Recurve is built by [Andy Bates](https://github.com/b8z-io).

The idea of a system-wide, REW-driven equalizer comes from
[eqMac](https://github.com/bitgapp/eqMac) (Apache-2.0); no eqMac code is used.
Theme and translation scaffolding follow
[Omacut](https://github.com/omacom-io/omacut) (MIT). Filter coefficients match
PipeWire's own. See `NOTICE`.

Licensed under MIT.
