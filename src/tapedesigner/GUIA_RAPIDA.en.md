# Tapedesigner for Carciofo, quick guide

Spanish version: [GUIA_RAPIDA.md](GUIA_RAPIDA.md)

Granular tape delay. The module outputs 100 % effect, with no mix of the original signal. Load `tapedesigner.bin` from wgd-modular.github.io/carciofo-firmware, in Chrome or Edge.

## Buttons

| Gesture | What it does |
|---|---|
| B1, tap | **Freeze.** Freezes the last seconds of tape (the length is given by Time); another tap releases it. |
| B1, double tap (less than 0.3 s) | Returns to live and records a loop (red LED that breathes). Another tap closes it and freezes it. With clock, whole pulses. Maximum 10 s. While that loop is frozen, Time does not change its length. |
| B1, held (0.8 s) | Recalls the memory: loads the last saved Freeze and freezes it. With no memory, the LED flashes orange. |
| B2, short press | Changes mode: Delay, Grains, Grains 2, Tape and back to Delay. |
| B2, 3 s | Erases the memory and the tape. The LED blinks red, faster and faster. |
| B2 pressed and then B1 | Changes the CV input mode (1, 2 or 3). The LED flashes 1, 2 or 3 times. The module always starts in mode 1. |
| B1 and B2 together, 3 s | Controls reset: everything to 0 (Pitch, Intervals and Filter to the center, speed ×1), leaves Freeze and the CV inputs return to mode 1. It does not erase the tape. White LED that blinks. |

## Pots per mode

| Mode | P1 | P2 | P3 | P4 |
|---|---|---|---|---|
| Delay (yellow) | Time | Feedback (with Freeze, Speed) | Balance | Position |
| Grains (blue) | Fragments | Density | Spread | Position |
| Grains 2 (turquoise) | Pitch | Intervals | Shape | Balance |
| Tape (violet) | Character | Intensity | Tape Sat. | Filter |

Each value is unique: Position and Balance, for example, hold the same value in the modes where they appear. The pot is the value: when the mode changes, a pot does nothing until you move it, and from that first turn the value goes to the pot position in about 150 ms (a soft jump can be heard if the value was different). Pitch, Speed, Position and Filter use pickup: the value stays as it was until the pot passes through it.

## What each pot does

- **Time.** Distance of the echo, from 1 ms to 2.5 s. With clock, it is a ratio of the pulse. With Freeze, it is the length of the frozen loop.
- **Feedback.** How long the repeats last. With Freeze it has no effect and the pot carries the loop **Speed**, which also carries the grains (they are born where the loop is, and with Spread at 0 they are always born from the center of the loop). STOP is at the center (it catches a little, and the LED stays steady violet), forward toward the right (×1 at 75 %, ×2 at the end) and reverse toward the left. Speed starts at ×1 each time Freeze is engaged.
- **Balance.** Mixes the echo with the grains.
- **Position.** Where the grains read on the tape. With Freeze, it shifts the loop like a tape moved by hand.
- **Fragments.** Length of the grains. With clock it goes by note values (1/128 to 2 bars, with triplets). In modes 2 and 3 it also sets how often a held note repeats.
- **Density.** How many grains are born. Without clock, up to 75 % of the pot more and more are born, and from there they overlap into a cloud. With clock, up to 50 % it sets how many of the 16 slots of a pattern sound, spread evenly (a Euclidean rhythm, the same on every pass), and from there it adds a second hit per slot, on the off-beat. With fragments longer than 1 s, Density raises the number of grains sounding at once less, so the cloud does not saturate. In modes 2 and 3 the held note always repeats and Density brings the repeats closer, from one per fragment to about 4 overlapping, which make a cloud.
- **Shape** (Grains 2). Window of each grain: pulse (left), ramp, triangle (soft bell, factory value) and saw (right), with a blend between each.
- **Pitch.** Transposition of the grains, from −12 to +12 semitones. The center is the original pitch and the LED turns white.
- **Intervals.** Which pitches the grains draw (none at the center). The LED turns white at the center.
- **Spread.** How much the grains differ from each other (at 0 they all come out the same). With clock, from 20 % it drops slots of the Density pattern, the weakest first, and decides them at random; at 100 % the rhythm is chance with the same density. In modes 2 and 3 it also sets how many grains are born per note, from 1 to 7, and spreads them in time, place and length.
- **Character** chooses the type of accident. There are nine equal zones of the pot, each with its color on the LED (table below).
- **Intensity** sets how deep the accidents are (how far the pitch deviates, how far it jumps, how much the level drops). They happen every now and then, in a low and almost fixed fraction of the fragments, and at 0 everything sounds clean.
- **Tape Sat.** is the wear and saturation of the tape, and also the wow and flutter of the delay: at 0 the reading is stable, and it rises with the pot.
- **Filter.** Acts at the output of the effect. The center is neutral, toward the left it is a low-pass (from 20 kHz to 200 Hz) and toward the right a high-pass (from 20 Hz to 6 kHz). It cuts at 24 dB per octave and gains resonance toward the extremes, which highlights the cutoff frequency. The original signal is not filtered.
- **Output.** A fast limiter moderates strong peaks (from about −6 dBFS) and raises the rest by 2 dB. It helps with clicks when cutting percussion. Each grain fades in and out over at least 2 ms.

## Characters

| Character | Pot zone | LED color |
|---|---|---|
| Clean | 0 to 11 % | dim white |
| Magnetic | 11 to 22 % | orange |
| Falted | 22 to 33 % | turquoise |
| Cutted | 33 to 44 % | yellow |
| Mechanic | 44 to 56 % | violet |
| Elastic | 56 to 67 % | pastel pink |
| Twisted | 67 to 78 % | green |
| Degraded | 78 to 89 % | magenta |
| Digital | 89 to 100 % | blue |

The LED shows the color of the character when Character is moved, with a white flash when crossing from one zone to another. Intensity raises its brightness.

## CV inputs

| Mode | CV1 | CV2 | Use |
|---|---|---|---|
| 1 (one flash, green) | Clock, rising edge from 0 to +5 V. It locks after three even pulses and follows tempo changes. | Added to Position | Time and Fragments are measured in pulses. An LFO or a sequence on CV2 travels the tape. |
| 2 (two flashes, magenta) | Gate | Place within the last 5 s of tape: from 0 to 3 V (3 octaves), in steps of one semitone | Microsampling keyboard. Each note fires grains from its place and, while the key stays down, repeats them. Low notes read older material and high notes the most recent. Position shifts the whole set backward. |
| 3 (three flashes, cyan) | Gate | Pitch, 1 V/oct, with 2 V as the original pitch | For playing pads with a keyboard. Shape becomes the note envelope: on the left it is percussive with a long tail, at the center almost square and on the right with a long attack and short tail. |

In modes 2 and 3 the grains are born only with the gate, the clock is not read, the length is set by Fragments and the speed is fixed. Only grains sound, so Balance should be toward them. The gate rises above 1.5 V and falls below 1 V. It is designed for a standard Keystep.

## LED

| Signal | Meaning |
|---|---|
| Mode color | Delay (yellow to orange, at rest it is the input level), Grains (blue to turquoise), Grains 2 (turquoise to green), Tape (violet to pink). Seen when changing mode and when moving a pot. |
| Freeze active | Breathes from violet to yellow. With the speed at STOP it stays steady violet, without breathing. |
| White | Pitch, Speed, Intervals or Filter exactly at their original or neutral value, when moved. |
| White flash | Saving the Freeze memory: one every 1.5 s while copying, two in a row while writing flash. It turns off when done. |
| Green, orange | Green flash: the memory was loaded. Two orange flashes: there is no memory. |
| Red | Blinking, erase countdown. Steady, the output is near clipping. |
| Tape, Character and Intensity | Each character has a color and Intensity raises its brightness. |

## First steps

- Connect a source to the input and the output to the mixer. In Delay, move Time and Feedback until you hear repeats that wear out.
- With B2 go to Grains and move Fragments, Density and Spread. In Grains 2 use Pitch and Shape.
- In Tape, raise Intensity and travel through Character. The Filter darkens or thins what comes out.
- With the input sounding, press B1 to freeze and move Position and the Speed in Delay.

Settings and last positions are saved about 2 s after the last change. Each Freeze replaces the memory (10 s of tape, saved to flash while the module is calm, about 20 s). It always starts live. If you power on with B1 and B2 pressed, factory values return.
