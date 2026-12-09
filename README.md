# Logo MIDI

Logo MIDI is a Windows x64 MIDI instrument and Logo graphics editor. **PyLogo
Groove** is a separate VST3 instrument that turns Python music scripts into
looping MIDI for a DAW. Both products are from **Dexter U.S.**

## Help manual

Read the [online Logo MIDI manual](https://dexter-us.github.io/logovst/). The
same HTML guide is included as `help.html` in the Windows package for offline
use, with the example scripts alongside it.

## PyLogo Groove

PyLogo Groove is a MIDI-only Python music instrument. Write loops with the
`music` commands and Python math, then route its MIDI output to a DAW synth.
See the [PyLogo Groove Python and music manual](https://dexter-us.github.io/logovst/pika-midi-vst3/help.html)
for the command reference and examples. The guide is also included in the
Windows package at `pika-midi-vst3/help.html`.

See [native/README.md](native/README.md) for the project details and build
instructions. The preserved FMSLogo source and its original notices are in
[`vendor/fmslogo-upstream`](vendor/fmslogo-upstream).

## Download the Windows package

The **Windows x64 package** GitHub Actions workflow builds the plugin with Visual
Studio and the Steinberg VST3 SDK, runs Steinberg's validator and the native
tests, and checks the bundle vendor metadata. A successful run uploads one
`logo-midi-windows-x64` artifact containing the CLI, VST3 bundle, and `examples`
folder. Download and extract it from the workflow run's **Artifacts** section.

The workflow can be started manually with **Actions → Windows x64 VST3 → Run
workflow**, or it runs when relevant project files change. The editor still
needs to be opened and exercised in a Windows DAW to verify host-specific GUI
behavior.

The command-line app can render Logo turtle scripts to SVG without a DAW:

```text
logo-midi.exe --graphics examples\turtle-square.lgo --output square.svg
```

It can also render the included music example to a MIDI file. The `examples`
folder is included for portable script editing and file dialogs.

## Licensing

The FMSLogo source remains under its original terms; retain
[`vendor/fmslogo-upstream/LICENSE.TXT`](vendor/fmslogo-upstream/LICENSE.TXT)
and all accompanying notices when distributing it.
