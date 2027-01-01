# Measuring, timing and the graphs, explained

The pictures here are of an invented room with invented faults, so that each
graph has something to show.

- [What you need](#what-you-need)
- [The process](#the-process)
- [The controls](#the-controls)
- [Timing](#timing)
- [Reading the graphs](#reading-the-graphs)
- [What cannot be corrected](#what-cannot-be-corrected)
- [When something goes wrong](#when-something-goes-wrong)

## What you need

A USB measurement microphone, its own calibration file, and a stand.

| Microphone | File | Where to point it |
| --- | --- | --- |
| miniDSP UMIK-1 | the `90deg` one | At the ceiling |
| miniDSP UMIK-1 | the other one | At the speakers |
| Dayton Audio OmniMic V2 | the `.omn` for its serial number | Between the speakers |

Dayton supplies one file and does not say which way it was measured. One file
normally means straight on, hence the advice. It matters only in the treble.
Whichever you choose, keep to it for the whole measurement.

Other microphones work when their file is a list of frequencies and levels.
Recurve remembers a file for each microphone. Positions measured with one cannot
be mixed with another; it asks you to start over.

## The process

About fifteen minutes. Pause all music first.

1. **Set up.** Press `M`. Choose the speakers, which means the DAC, and the
   microphone, and load its file. Start with a low **Sweep level**.
2. **Up close.** Put the microphone 50 cm in front of the left speaker, level
   with the tweeter, and press **Measure left**. The same on the right. This is
   optional. Without it, only the bass is corrected.
3. **At your seat.** Put the microphone where your head normally is and press
   **Measure**. Each speaker plays a rising tone of about five seconds. The first
   time, three chirps follow: left, right, left. They time one speaker against
   the other.
4. **Around it.** Four more: 20–30 cm to the left, to the right, forward and
   back. Correcting lows against highs needs at least three positions.
5. **Choose** a target and the rest of the controls below.
6. **Check it**, with the microphone back at the seat. Recurve plays the
   correction and measures what becomes of it.
7. **Use this.** It is saved as a new preset.

Two pairs of speakers that play together, or stacked ones, are heard as one at
the seat but not at 50 cm. Measure up close at the distance where both sound like
one, or leave that step out.

## The controls

| Control | What it does |
| --- | --- |
| **Target: Flat** | Every note equally loud. Thin to many ears. |
| **Target: Warm** | A little more bass and a gentle slope. A good start. |
| **Target: Harman** | More bass, after what most listeners preferred in tests. |
| **Bass** | How much bass Warm and Harman ask for. |
| **Range: Bass** | Corrects up to 500 Hz, where the room rules. |
| **Range: Full** | Also corrects the speakers themselves, up to 15 kHz. |
| **Timing** | See [below](#timing). |
| **Strength** | How much of the correction is made. If the sound has lost its life, try 70 %. |
| **Soften** | A broad cut around 3 kHz, where harshness lives. |
| **Treble** | A lift above about 4 kHz. |
| **Left, Right, Together** | A correction for each speaker, or one for both. |
| **Show FFT** | The unsmoothed spectrum behind the curves. |

In the main window, **Same loudness** makes Bypass play as loud as the
correction. Louder nearly always sounds better, so leave it on when you compare.
**Timing on/off** plays the same correction with and without its timing.

## Timing

Tone is how loud each note is. Timing is when it arrives. A drum is one event,
and a speaker spreads it out: the woofer is slower than the tweeter, the crossover
between them delays some notes more than others, and one speaker is often nearer
than the other.

| Setting | What it does | Delay |
| --- | --- | --- |
| **Off** | Tone only | None |
| **L/R** | Holds back the nearer speaker until the other catches up, and turns down the louder one. Voices settle in the middle. | Under a millisecond or so, on one side |
| **Full** | Also lines up lows, mids and highs | 20 ms on everything, up to 50 ms when the bass is very late |

**Why the delay?** Nothing can make the bass come sooner. Instead everything else
waits for it. For music it does not matter. For video, 20 ms is too little to
see; at 40 ms or more some people notice lips running ahead, and most players can
shift the sound to match. For games, or playing an instrument through it, use
**L/R**.

**Late bass.** A subwoofer often comes late: its own processing, its crossover and
its distance all add up. Recurve says which note is latest and by how much, before
and after. It cannot tell the subwoofer from the room by itself: bass waves are
longer than most rooms, so every position close to your seat hears the same.
Left and right get the same filter, as they share the bass.

**How left and right are timed.** The computer's DAC and the microphone each run
on their own clock, and those drift apart. So the left speaker chirps twice, with
the right one in between: the two left ones show the drift, and that is taken out.

**How lows and highs are lined up.** From each position Recurve works out how
late every note is, beyond what its loudness alone explains. What comes from the
speaker is the same at every position. What comes from the room changes as the
microphone moves. Only the part that stays the same is corrected, between about
35 Hz and 6 kHz, and by no more than 30 ms. If it would not make the timing at
least a tenth tighter, Recurve leaves it out and says so.

The filter that does it changes time and not level: within a quarter of a
decibel, the tone stays as it was.

**Needs** Windows, or Linux with PipeWire 1.6 or later. PipeWire 1.4 cannot do it
safely, so Recurve does not offer it there.

## Reading the graphs

**Explain…** opens them. Choose the speaker at the top.

### Fit

![Fit, with the FFT behind it](../assets/measuring/fit-fft.png)

The room as it is, the target, and what the correction should make of it, all
smoothed as the ear does. Letters mark what stands out, and the list says why.
With **Show FFT**, the raw spectrum lies behind.

- **Boom**: the room adds to this note. EQ handles it well.
- **Dip**: an echo cancels this note. EQ mostly cannot help.
- **The speaker is loud at…**: seen up close too, so it is the speaker.
- **Bass ends near…**: nothing below is boosted, to spare the woofer.

### Room

![Room](../assets/measuring/room.png)

Take a tape measure and type in the room, both speakers and the seat under
**Measurements**, or drag them. The room starts empty. Then press **This is my
room**.

- **Speakers**: to the tweeter. With two pairs playing at once, the pair nearest
  your ears.
- **Seat**: where the microphone stood for the first position.
- **Things in the room.** Add the large ones: a coffee table, sofa, TV, cabinet,
  bookcase, window or anything else. Each is a **box** or a **flat panel**, and
  **hard** or **soft**. Soft means cushions, curtains and carpet: their echoes are
  taken to be weak. A window is a hard panel at a wall. Recurve only ever puts an
  echo down to a wall or to something you added.
- **A few centimetres matter.** Recurve compares your numbers with the timing it
  measured between the speakers, and says so when they disagree.

What you get:

- **Echoes with names.** Each one Recurve heard, the surface it most likely came
  off, and the spot on it. *Perhaps* means that the distance fits less well,
  that another surface fits about as well, which is common in a small room, or
  that it bounced twice, which many ways do.
- **Booms.** Which walls hold the note. Point at one to see where in the room it
  is loud and where it is quiet.
- **Dips.** Which surface returns the sound out of step.

The same reasons appear under Fit and Timing.

**Plan** shows the room from above and from the side. **3D** shows it as a box to look
into: drag to turn it, scroll to come closer. Point at an echo in the list to light up its
way through the room, or at a boom to see on the walls where that note is loud.

**Before you buy a panel,** hang a thick blanket or lean a cushion at the spot and measure
once more. That takes **Start over**, so use the correction first: it stays as a
preset. If the echo is weaker, that was the place. A name comes from distance and loudness alone, and something you did not enter can be
just as far away.

**Room files.** **Save…** writes the room to a file, and **Open a room file…** reads
one, from another computer or from a scan. Nothing in a file is believed at once: go
through the walls, speakers, seat and things, correct what is wrong, and press **This is
right** on each. Until you have, Recurve does not use the room. **Back to my room**
returns the one you had.

```json
{"recurve_room": 1, "width": 3.4, "length": 4.3, "height": 2.4,
 "left": [0.75, 0.5, 1.0], "right": [2.6, 0.55, 1.0], "seat": [1.7, 2.6, 1.15],
 "things": [{"name": "coffee table", "corner": [1.1, 1.3, 0.42], "size": [1.2, 0.6, 0], "soft": false}]}
```

Metres, facing the speakers: from the left wall, from the front wall, from the floor.
`corner` is a thing's lowest numbers and `size` its extent the same way, with one 0 for a
flat panel. Only the three sizes of the room are required.

The room is taken to be a box. Sloping ceilings, alcoves and open doors are not in
it. It only explains; the correction still comes from the microphone.

### FFT

![The raw FFT](../assets/measuring/fft.png)

The same sweep at the seat with nothing smoothed. Each bin of the transform is
0.7 Hz wide. The comb of narrow teeth is echoes mixing with the direct sound. Move
your head by a hand's width and every tooth moves, so correcting them would be
wrong everywhere but at one point. The curves in **Fit** are this, averaged.

The line underneath is the noise of the room. Where the spectrum comes within
10 dB of it, the measurement says little; raise the sweep level.

### Decay

![How each bass note dies away](../assets/measuring/decay.png)

The bass at once, and what is left of it every 40 ms. In a good room the colours
fall evenly. Here one peak at 67 Hz stands long after its neighbours have gone:
the note that booms. EQ makes it quieter, so there is less of it to die away. Only
bass traps make it die faster.

### Filters

![Every filter](../assets/measuring/filters.png)

Each filter's own shape, their sum, and what each is for. Point at one in the
list to pick it out.

### Speaker

![The speaker by itself](../assets/measuring/speaker.png)

From the sweep up close, using only the first 6 ms, before the room answers.
Straighter is more neutral. Below 300 Hz such a short moment says nothing.
It is shown whatever **Range** is set to, but only corrected on **Full**.

### Timing

![Timing](../assets/measuring/timing.png)

How many milliseconds late each note is. Lower and flatter is tighter. Green
marks where all positions agree; only that can be corrected.

**One drum hit**, below the graph, shows the same as time. Each bar is one part of
the hit, from the deep bass to the click of the stick. Dark is how long Recurve
holds it back, light is how late the speaker and the room make it, and the mark at
the end is when it reaches you. The thin line is the click: the closer the marks
are to it, the tighter the hit. **Without** and **With** switch the filter off and
on in the picture only, not in what you hear. A part is left out when your
speakers do not play that low, or when the positions do not agree on it.

The **?** beside **Timing** on the Measure screen opens this page.

The list has the strongest echoes and how much further each one travelled. Enter
your room under [Room](#room) and it says which surface each one came off, and
where to put something soft. That does what no filter can.

### Check

What the correction really did at the seat, measured, against what was there
before. Small differences from the prediction are normal, because the microphone
is never back in exactly the same place.

**Save report** writes everything into one file in Documents.

## What cannot be corrected

- **Deep, narrow dips.** The sound and its echo cancel. Boost the note and you
  boost the echo with it. Move the speaker or the seat.
- **Echoes.** EQ changes their tone, not that they are there.
- **Distortion**, and bass a speaker cannot make.
- **A subwoofer of its own accord.** When it shares the left and right outputs, it
  is corrected as part of both speakers. **Timing: Full** can hold back everything
  above it, but its own level, phase and crossover are set on the subwoofer.

## When something goes wrong

| It says, or does | What to do |
| --- | --- |
| *The recording slipped* | The sweep lost its timing on the way, which no room does. Close other programs and **Measure again**. Tone is hardly affected, but echoes and timing are. |
| *Notes near 250 Hz came 20 ms late* | Usually an echo in the room. Press **Keep it**. |
| *Notes near 250 Hz came 11 ms early* | Some sound may have been lost. Press **Measure again**. |
| *The sound broke up during the sweep* | Close other programs and try again. |
| *The sweep is barely louder than the room* | Raise the sweep level, or quieten the room. |
| *Another microphone did the measuring* | Choose that one again, or press **Start over**. |
| Left and right were not timed | Press **Start over**; the chirps come with the first position at the seat. |
| The correction sounds quieter | It is, to leave room for boosts. Turn the amplifier up, and compare with **Same loudness** on. |
