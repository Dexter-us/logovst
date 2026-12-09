# PyShift Delay

PyShift Delay is a separate VST3 audio effect from Dexter U.S. It embeds the
bounded PikaPython runtime already used by PyLogo Groove, but exposes only
Python math and the effect-specific `delay` module. It is an audio effect, not a
MIDI instrument.

## Script commands

```python
delay.tap_ms(milliseconds, semitones, feedback, level)
delay.tap_beats(beats, semitones, feedback, level)
```

Each call adds one echo tap. Scripts can use Python arithmetic, loops,
conditionals, and the supported `math` module. A script can define at most 16
delay taps.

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

Tap limits are 10–4000 milliseconds or 1/64–2 beats, -12 to +12 semitones,
0–0.95 feedback, and 0–2 tap level.

The pitch shifter uses overlapping 100 ms grains. Strong pitch changes can add
audible grain texture or soften transients; this is a lightweight first version,
not a phase-vocoder quality shifter.

## Examples

- `examples/pitch_steps.py` — four beat-synced echoes with changing pitch.
- `examples/tape_echo.py` — a loop that generates four taps for Tape mode.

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
