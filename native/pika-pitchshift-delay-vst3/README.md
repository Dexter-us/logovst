# PyShift Delay

PyShift Delay is a separate VST3 audio effect from Dexter U.S. It embeds the
bounded PikaPython runtime already used by PyLogo Groove. Scripts choose the
effect-specific `delay` or `music` profile; both also expose `math` and the
restricted `random` module. It is an audio effect, not a MIDI instrument.

## Script commands

```python
delay.tap_ms(milliseconds, semitones, feedback, level)
delay.tap_beats(beats, semitones, feedback, level)
delay.swing(percent)
delay.ratchet(density)
delay.ratchet_spacing(density)
```

The lower-level `delay` API remains available. Alternatively, import `music` to
generate taps from the existing MIDI note language:

```python
import music

music.velocity(96)
music.gate(0.8)
music.swing(58)
music.ratchet(4.1)
music.note(60, 1.0)
music.rest(0.25)
music.note(67, 0.5)
music.chord([60, 64, 67], 0.5)
```

In music mode, generated note-off events become beat-based delay taps. A note's
end position sets its delay time, its MIDI pitch relative to 60 sets the
semitone shift, and velocity sets level from velocity/127. Chords create one
simultaneous tap per pitch; rests move the timeline without creating taps.
Gate, swing, ratchets, anticipation, extension, steal, and beat-following WAIT
shape generated note timing. Music-generated taps use 0.25 feedback. Keep
`music` and `delay` APIs in separate scripts.

Both modes support Python arithmetic, loops, conditionals, `math`, and `random`.
Call `random.seed(value)` to make generated patterns repeatable at Prepare time.
A script can define at most 16 delay taps. In direct `delay`
mode, `delay.swing()` uses the same 50–75% eighth-note timing map as
`music.swing()` in PyLogo Groove. `delay.ratchet()` or
`delay.ratchet_spacing()` applies to the next `delay.tap_beats()` call. The dry
input is hit one: `delay.ratchet(4.1)` adds four delayed hits, while
`delay.ratchet_spacing(4.1)` adds three at the same subdivision spacing and
leaves the rest of the interval silent.

The script runs when the user presses **Prepare**. It creates a bounded native
delay plan before playback; the audio callback runs native DSP only. The
effect's Python profile does not expose file access or arbitrary Python module
imports.

## Controls

- **Pitch behavior — Independent:** pitch changes without changing the
  configured delay interval.
- **Pitch behavior — Tape:** pitch and repeat interval move together. A
  one-octave pitch-up halves the repeat interval; a one-octave pitch-down
  doubles it.
- **Tempo source:** DAW sync or internal tempo (30–300 BPM). Beat-based taps
  follow the selected tempo. Millisecond taps remain fixed.
- **Dry/Wet:** blends the unprocessed input with the delay output.

In music mode, MIDI pitches 48–72 map to -12 through +12 semitones relative to
MIDI 60. The music profile exposes note, chord, rest, velocity, gate, WAIT,
steal, extend, anticipate, swing, and ratchet commands. It omits MIDI output,
channels, pitch bend, and tempo commands. Both script profiles support the
bounded `random` module (`seed`, `random`, `randint`, `randrange`, `uniform`);
file access and arbitrary imports remain unavailable. Use the plugin's tempo
controls instead of `music.tempo`.

Tap limits are 10–4000 milliseconds or 1/64–4 beats, -12 to +12 semitones,
0–0.95 feedback, and 0–2 tap level.

The pitch shifter uses overlapping 100 ms grains. Strong pitch changes can add
audible grain texture or soften transients; this is a lightweight first version,
not a phase-vocoder quality shifter.

## Examples

- `examples/pitch_steps.py` — four beat-synced echoes with changing pitch.
- `examples/tape_echo.py` — a loop that generates four taps for Tape mode.
- `examples/swing_ratchet.py` — swing, fractional ratchet, and spacing-only
  ratchet timing.
- `examples/music_taps.py` — note, rest, chord, velocity, swing, and ratchets
  generate the taps.

## Build and test

The Windows package workflow fetches the pinned PikaPython and VST3 SDK
dependencies and builds this target with the rest of the native products.

For the script compiler and DSP tests on a local machine with PikaPython already
generated:

```sh
cmake -S native -B native/build-pyshift \
  -DLOGO_MIDI_BUILD_PIKA_RUNTIME=ON \
  -DLOGO_MIDI_BUILD_TESTS=ON
cmake --build native/build-pyshift --config Release
ctest --test-dir native/build-pyshift --output-on-failure
```

To include the VST3 bundle, also set `LOGO_MIDI_BUILD_VST3=ON`,
`LOGO_MIDI_BUILD_PYSHIFT_DELAY_VST3=ON`, and `VST3_SDK_ROOT` to a VST3 SDK
checkout.
