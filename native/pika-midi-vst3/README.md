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
`ceil`.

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
