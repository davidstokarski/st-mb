# ST MB — guide for agents

ST MB is the multiband compressor of the ST family: up to eight bands placed freely in the spectrum, with gaps or joined,
each compressing or expanding downwards or upwards. Built on the shared module in `../st-shell`
(https://github.com/davidstokarski/st-shell).

Read the shell docs first:

- `../st-shell/CLAUDE.md`: non-negotiables (design, real-time safety, native menus, verification)
- `../st-shell/docs/DESIGN.md` ("Silk style"), `../st-shell/docs/ARCHITECTURE.md`, `../st-shell/docs/EXAMPLES.md`
- `../st-comp` is the single-band compressor, `../st-eq` has the display this one is related to (bands on a line,
  analyser, linear phase), `../st-sat` is the family's reference.

Plugin-specific notes:

- North star: one window. The full-window display carries the bands (colour = slot, the same order as ST EQ), the gain line,
  the live gain change as thin threads and the spectrum in the bands' colours; a panel of smoked glass floats over it
  with the controls of the selected band around the Threshold dial. Bands have no names anywhere on the display.
  Calm and thin: no decoration, nothing pops. Never mention other companies' products, presets or artwork, in code,
  comments, docs or tests.
- Parameters: `Source/Params.*`. IDs, the order of choices and the ranges are permanent. `tests/FrozenParameters.h` is the list
  that guards them: if that suite fails, fix the code, not the list (append new parameters to it).
- A band's slot is its identity (`b1_` .. `b8_`, colour), not its place in the spectrum: bands can be in any order. Everything
  that adds, removes, splits or joins bands goes through `Source/ui/BandActions.*` (one undo step each).
- DSP: `Source/dsp/Engine.*` is the whole path, independent of the processor; its header is the contract. With no band used
  the output is the delayed input. `Source/dsp/BandShape.*` says how much of a band's gain applies at a frequency: the
  displays draw with it, so it must follow what the engine really does (tests compare them). `Engine::staticGainDb` is
  the curve of a band.
- Delta (`EngineSettings::delta`) is mix x (input - bands without their fixed Gain), before solo and mute, without the output gain.
  While it is on, a second set of shelves (or of linear gains) runs beside the sound; while it is off nothing differs from 0.1.8,
  to the last bit (`--only "sound of 0.1.8"`). `b<n>_release_fast` counts while `b<n>_release` is at its 5 ms
  (`st::Knob::setLowerRange`). New instances, Init and every added band link their channels by half; the default stays 100 %.
- Gestures go by the shell's numbers (`ui/Gestures.h`): what lies under the pointer stays there (`st::PointerTrail`), everything else
  turns like a knob (`st::ValueDrag`), the wheel is `st::WheelTurn`. A pill, an edge and an end of the listening range each stand for one
  value (`BandDisplay::valueOf`) that is typed, reset and turned there, and has its menu; how far an edge may go and where a reset puts
  it is in `BandActions` (`getEdge`, `getUsualPlace`).
- Processor (`Source/PluginProcessor.*`): the sound is processed in chunks of 64 samples with the parameters read before each.
  Changes of phase, oversampling or latency are noted by the parameter listener (it may run on the audio thread, so it
  posts nothing) and applied by a timer on the message thread: `applyPendingChanges`. `configLock` keeps that apart from
  a `prepareToPlay` on another thread; never take the callback lock (`suspendProcessing`) while holding it.
  Broken numbers (nan in a session, NaN in the sound) are stopped here, so the engine doesn't have to look for them. The
  host's bypass button is our Bypass parameter (`getBypassParameter`), which keeps the latency.
- Presets (`Source/FactoryPresets.cpp`): bands go into the slots from low to high so the colours run in order. Written for
  about -18 dBFS RMS; the preset suite prints the level change and the strongest gain change per band on a test sound:
  read those numbers after changing one. "Init" comes from the shell.
- While music plays only what looks different may be drawn anew. `BandDisplay::tick` tells the raster what kind of thing has
  changed (`BandRaster::update`), and the raster finds the rows that look different: only those are worked out and repainted.
  What stands still is kept as pictures (the dial's face and number, the output meter's scale), each with a state that holds
  everything it depends on. The glass renews its blur only when something behind it has changed. The suites "display picture"
  (against `tests/PlainRaster.h`, the plain way to draw it) and "display kept pictures" guard this; `--load` measures
  (options: `st_load.h` in the shell; `--only panel`: four bands at work and one open).
- Multiview module: `Source/ui/Strip.*`. Other plug-ins render it off screen: knobs and clicks only, no text fields or
  captured mouse of its own.
- Colours, fonts, icons: `st::Theme` (set in `Source/ui/Style.cpp::applyTheme`), `stmb::bandColour`, `st::fonts`, `st::icons`.

Verify:

- `StMbPluginTests` (configure with `-DSTMB_BUILD_TESTS=ON`): every `tests/*.cpp` is compiled in and registers its suites
  (`tests/Harness.h`). `--list`, `--only <text>[,<text>]`. "processor: ..." is `tests/PluginTests.cpp`: layouts, block sizes,
  rates, latency, sessions, presets, A/B, undo, random setups, changes while a real audio thread plays, broken input, memory
  on the audio thread, CPU print, multiview module. Checks that need the real engine say SKIPPED when it is missing:
  the summary line must not show any.
- On macOS the tests run with a temporary home folder, so they never touch the user's presets and settings (setting `HOME`
  alone would not do that).
- `StMbPluginTests --snapshot <dir> [--shot <text>]` writes the window states and the multiview module as PNGs at 2x. Look at
  them. `docs/screenshot.png` is `01_design`.
- `auval -v aufx Stmb StAu`. The plug-in code is `Stmb`, the bundle id `com.staudio.stmb`: permanent.
- Release: `scripts/release.sh`. Windows: the "Windows" workflow (see `../st-shell/docs/WINDOWS.md`).
- Anything reusable belongs in st-shell, not here.
