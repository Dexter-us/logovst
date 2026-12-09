# PyLogo Groove MIDI VST3

PyLogo Groove is a separate 64-bit VST3 instrument. It embeds the
MIT-licensed PikaPython v2 interpreter and exposes the `music` binding and
Python `math` modules. It does not include the FMSLogo interpreter or
drawing/hardware commands.

Before configuring the Windows VST3 build, install Python 3.10+ and PyYAML,
then run the preparation script with the PikaPython v2 CLI:

```powershell
python native/pika-midi-vst3/prepare_pikapython.py `
  --cli C:\path\to\PikaPython\skills\pikapython-cli\scripts\pikapython-cli.py

cmake -S native -B native\build-vst -A x64 `
  -DLOGO_MIDI_BUILD_VST3=ON `
  -DLOGO_MIDI_BUILD_PIKA_VST3=ON `
  -DVST3_SDK_ROOT=C:\path\to\vst3sdk
cmake --build native\build-vst --config Release
```

The preparation script pins PikaPython to a known v2 commit and applies a small
runtime instruction budget so an accidental infinite Python loop cannot hang
the host. Scripts also have source-size and generated-event limits. The runtime
and script execute outside the audio processing callback. Scripts are limited
to 64 KiB, 1,000,000 runtime instructions, 8,192 MIDI events per loop, and
loops between 1/64 and 100,000 beats when they contain notes.

PikaPython is distributed under the MIT license; see `LICENSE-PikaPython.txt`.

The plugin provides `tempo`, `channel`, `velocity`, `gate`, `note`, `chord`,
`rest`, `wait`, `steal`, `extend`, `anticipate`, `control_change`,
`program_change`, `pitch_bend`, `slide`, `ratchet`, `ratchet_spacing`, and
`swing`. Python supports basic numeric expressions, variables, lists, loops,
conditionals, and `math` functions such as `sqrt`, `sin`, `cos`, `floor`, and
`ceil`, plus the sandboxed `random` module.

Pika is built with the explicit `dexter-audio-core` capability profile rather
than the upstream full profile. It keeps the language features used for music
scripts and helper functions, while excluding filesystem, network, device,
class, and arbitrary native-object/buffer APIs. A future effect can add its
own narrowly scoped audio-buffer bindings without enabling those capabilities
for this MIDI instrument.

When the script text stays unchanged, the editor keeps its compiled Pika program
and executes it again on Run instead of parsing and compiling it each time.
Each run resets script and MIDI-planning state; random-number state continues
normally. The generated MIDI plan is still built before the audio callback, so
this optimization does not run Python on the audio thread.

An optional Release benchmark compares full compile-and-run with repeated runs
of an already prepared program. It also compares a per-sample Python `math.sin`
loop with the prepared native block-math API at 64 to 1,024 frames. The existing
scalar `math` bindings already call native C math functions; this work keeps
their behavior unchanged and avoids adding checks or changing numeric results.

```sh
cmake -S native -B /tmp/pylogo-bench -DLOGO_MIDI_BUILD_PIKA_RUNTIME=ON \
  -DLOGO_MIDI_BUILD_BENCHMARKS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/pylogo-bench --target pika_midi_script_benchmarks
/tmp/pylogo-bench/pika-midi-vst3/pika_midi_script_benchmarks
```

The separate `pika_audio_runtime` library provides a block API for future
effects. The current PyLogo Groove plug-in remains MIDI-only and does not use
this library. Scripts can use:

```python
import audio

audio.gain(0.8)                 # Multiply every output sample
audio.offset(-0.1)              # Add a constant to every output sample
audio.sine_mix(440.0, 0.15)     # Add a 440 Hz sine wave
```

`PreparedAudioScript` compiles the Python source and allocates its execution
storage before playback. Its `process` method runs the script once per block;
the audio commands loop over the native float buffer instead of making a Python
call or creating a Python value for each sample. It accepts blocks up to 4,096
frames, has a 250,000-instruction limit per block, and restores the original
input samples if the script fails. Sine phase continues between blocks.

Do not construct or compile an effect script on an audio callback. The block
runtime uses preallocated storage, has fixed execution limits, and is
single-threaded per instance. Any host integration must still verify
allocation-free execution and callback timing on the target platform before
running it in a real-time callback. This library is a reusable runtime
component, not a finished audio-effect plug-in.

The editor also has a `WAIT Timing` parameter. `Beat-following` is the default
and makes WAIT durations follow the selected tempo. `Clock-time` preserves
the WAIT's Logo tick duration when DAW sync is enabled, while notes and rests
continue to follow DAW beats. With internal tempo selected, WAIT already keeps
its converted clock duration.

Open the PyLogo Groove help page in `pika-midi-vst3\help.html` in the Windows
package (`help.html` beside this README in the source tree) for the command
reference and Python math guide. The bundled examples are `four_bar_loop.py`,
`python_math_scale.py`, and
`music_commands_tour.py`; the Windows package copies them into `examples/pika`
and `Scripts`.

Load and Save share one directory. The portable package uses its `Scripts`
folder beside `examples`. If the VST is installed by itself, scripts default to
`%LOCALAPPDATA%\Dexter U.S.\PyLogo Groove\Scripts`. A folder selected in the
file dialog is remembered across editor sessions.
