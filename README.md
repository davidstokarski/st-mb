# ST MB

A multiband compressor without fixed bands. Put up to eight bands where the sound needs them, next to each other or with
gaps: what no band covers passes untouched. Each band compresses or expands, downwards or upwards, with its own threshold,
range, timing and side chain. It is part of the ST family, built on [st-shell](https://github.com/davidstokarski/st-shell):
the same header, presets, A/B, undo, multiview and design language as [ST EQ](https://github.com/davidstokarski/st-eq),
[ST Comp](https://github.com/davidstokarski/st-comp), [ST Sat](https://github.com/davidstokarski/st-sat) and
[ST Split](https://github.com/davidstokarski/st-split).

![ST MB](docs/screenshot.png)

**Download (macOS 11 or later, Apple Silicon + Intel):**
[ST-MB-macOS.zip](https://github.com/davidstokarski/st-mb/releases/latest/download/ST-MB-macOS.zip).
Copy `ST MB.vst3` to `~/Library/Audio/Plug-Ins/VST3/` and `ST MB.component` to `~/Library/Audio/Plug-Ins/Components/`.
The same folders in `/Library`, for every user of the Mac, work too.
The builds are ad-hoc signed. If macOS blocks them, run
`sudo find /Library/Audio/Plug-Ins ~/Library/Audio/Plug-Ins -name "ST MB.*" -exec xattr -dr com.apple.quarantine {} +`.
It asks for your Mac password, which stays invisible while you type.

**Download (Windows, 64-bit):**
[ST-MB-Windows.zip](https://github.com/davidstokarski/st-mb/releases/latest/download/ST-MB-Windows.zip).
On Windows (64-bit, VST3), extract the zip and run `Install.cmd`, or copy `ST MB.vst3` to
`C:\Program Files\Common Files\VST3\`. The builds aren't code-signed yet: if Windows warns you, choose More info, then Run anyway.

**Download (Linux, 64-bit):**
[ST-MB-Linux.tar.gz](https://github.com/davidstokarski/st-mb/releases/latest/download/ST-MB-Linux.tar.gz).
On Linux (64-bit Intel / AMD, VST3; Ubuntu 22.04, Debian 12, Fedora 36 or newer), extract the archive and run `./install.sh`,
or copy `ST MB.vst3` to `~/.vst3/`.

## Bands

A new instance is empty. Click the **+** on the line (or double-click empty space) to add a band. Drag its handle up or
down for the gain and sideways to move the band, and drag an edge to make it wider or narrower. An edge that comes close
to a neighbour snaps to it: the two bands are then joined and dragging that edge moves both; the button on it pulls them
apart. Right-click a band for everything else, such as splitting it.

The handles answer like knobs: double-click one to type its value (a pill's gain, an edge's frequency), Cmd-click (Ctrl-click on
Windows and Linux) or Option-click (Alt-click) to reset it. A reset takes the gain back to 0 dB, makes the band two octaves wide from its
other edge, or puts the edge of two joined bands in the middle of both. Option-drag (Alt-drag) a pill to set the threshold. The wheel
over a band turns its Range, with Cmd (Ctrl) over a pill its gain, and over an edge its frequency. The ends of a custom listening range,
at the top of the display, work like edges; they reset to the band's own.

Every band has:

| Control | What it does |
|---|---|
| **Mode** | **Compress** turns down what is above the threshold, **Expand** what is below it. **Compress Up** lifts what is below the threshold, **Expand Up** what is above it. |
| **Threshold** | The level where the band starts to work (-60 to 0 dB). |
| **Range** | The most it may change the level, up to 36 dB. The dotted line in the display. |
| **Ratio**, **Knee** | How strongly it works (1 to 100, the last step is infinity) and how softly it starts. |
| **Attack**, **Release**, **Auto** | How fast it follows and lets go; Auto adapts the release to the sound. Release goes down to 0.1 ms: below 5 ms the same knob moves a second parameter, so automation from older versions means what it did. |
| **Lookahead** | Up to 20 ms, so fast hits are caught in time. Adds latency. |
| **Gain** | Turns the whole band up or down, up to 24 dB. |
| **Link**, **Channels** | How much both sides move together (50 % in a new band), and whether the band works on Stereo, Mid, Side, Left or Right. |
| **Listens to** | The band itself, a range of its own, or the side-chain input (the band's range there, or a range of its own). |
| **Solo**, **Mute**, power | Hear the band alone, take it out, or leave its range untouched. |

## The whole plug-in

- **Phase**: Zero Latency, or Linear Phase (adds latency).
- **Slope** of the band edges: 12, 24 or 48 dB per octave.
- **Oversampling**: off, 2x or 4x, for very fast attack and release times.
- **In**, **Mix**, **Out** and **Bypass**. **Delta** plays only what the bands' dynamics take away or add, without their Gain and
  without Out: click to switch it, or press and hold to listen until you let go. Solo and Mute work on it too. Presets and A/B leave
  Delta and Bypass as they are. Latency is reported to the host, and Mix and Bypass are aligned to it.
- The display shows the spectrum in the colours of the bands, the gain line, and the live gain change of each band as
  threads between the line and where the level is at that moment.
- Gestures, as everywhere in the family: drag to change, Shift to drag finely, the wheel for small steps (0.2 dB a notch),
  double-click to type a value, Cmd-click (Ctrl-click on Windows and Linux) or Option-click (Alt-click) to reset, right-click for the
  menu. In a menu the wheel goes to the next entry, but not in Phase and Oversampling, which change the latency.

## Presets

26 factory presets in Basics, Mix Bus, Vocals, Drums, Bass, Guitars, Repair and Creative. They are written for tracks and
mixes around -18 dBFS RMS, with small ranges, so a louder or quieter recording doesn't push a band too far. If a band
does nothing or too much, move its threshold first.

## Multiview

The header's multiview button shows every ST plug-in in the session, track by track. ST MB's module there has the bands
with their live gain change over the output spectrum, a bypass switch, and Threshold, Range and Gain of one band: click a
band to turn the knobs to it.

## Build & test

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSTMB_BUILD_TESTS=ON && cmake --build build
./build/tests/StMbPluginTests_artefacts/Release/StMbPluginTests                          # every test
./build/tests/StMbPluginTests_artefacts/Release/StMbPluginTests --snapshot /tmp/stmb     # pictures of the window
auval -v aufx Stmb StAu
```

It uses `../st-shell` if it is checked out next to this repo (or `-DST_SHELL_DIR=<path>`), otherwise it fetches it. On macOS
the build installs the plug-ins into `~/Library/Audio/Plug-Ins`; `-DST_COPY_AFTER_BUILD=OFF` leaves them in the build
folder. Windows and Linux builds run on GitHub (`.github/workflows`). Release: `scripts/release.sh`.

## License

Copyright © 2026 David Stokarski. ST MB is free software under the
[GNU Affero General Public License, version 3](LICENSE) (`AGPL-3.0-only`), and so is every version published before the
license was added. Use it, change it and share it: whoever gets a copy from you, changed or not, gets the same
license and the source code. There is no warranty.

The license does not cover the names "ST MB" and "Stokarski Studios" or the ST logo (its section 7e). Pass on unchanged
copies under them, but give a changed version a name and a logo of its own.

Built on [ST Shell](https://github.com/davidstokarski/st-shell) and [JUCE](https://juce.com) (both AGPL-3.0). All licenses of
parts by others:
[THIRD-PARTY-LICENSES.txt](https://github.com/davidstokarski/st-shell/blob/main/resources/licenses/THIRD-PARTY-LICENSES.txt).
