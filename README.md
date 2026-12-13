# Color Grade

Live colour correction for **Resolume Arena on macOS**, as one FFGL 2.x effect:
Premiere's Lumetri → Basic Correction panel, parameter for parameter, plus
gamma and R/G/B gain for the LED processor's own controls. For matching
cameras during a show, and for correcting what goes to the wall without
touching the LED processor. Part of the Planet 6 tools; its slice-based
siblings live in
[planet-6/advanced-output-plugins](https://github.com/planet-6/advanced-output-plugins).

## Download and use

A ready-made plugin (universal: Apple Silicon and Intel, macOS 11 or later,
Resolume Arena 7.3+) is on the
[latest release](https://github.com/planet-6/colorgrade/releases/latest).

1. Quit Resolume, download `ColorGrade-<version>-macOS.zip` and unzip it.
2. Double-click `Install.command`. It copies `ColorGrade.bundle` to
   `~/Documents/Resolume Arena/Extra Effects/`, moves an older copy to the
   Trash (or to `~/Documents/Resolume Arena/Replaced Plugins/`) and removes
   the download quarantine. Neither the installer nor the
   bundle is notarized (ad-hoc signed only), so if macOS refuses to open the
   installer: System Settings > Privacy & Security > Open Anyway (on macOS 14
   and older, right-click > Open also works). Allow Terminal access to the
   Documents folder if asked.

   By hand instead: copy the bundle into that folder (or a plugin folder you
   added in Arena's Preferences) and run
   ```sh
   xattr -dr com.apple.quarantine "$HOME/Documents/Resolume Arena/Extra Effects/ColorGrade.bundle"
   ```
3. Start Resolume Arena and find **Color Grade** in the Effects tab.

`INSTALL.txt` and `USER_GUIDE.txt` in the zip have the details, including how
to uninstall.

## Build from source and develop

### Requirements

- **macOS** — the plugin builds a `.bundle`; `CMakeLists.txt` fails fast on
  anything else.
- **Xcode Command Line Tools** — `xcode-select --install`
- **CMake 3.21+** — `brew install cmake`
- **Resolume Arena or Avenue**

### Building

```sh
git clone --recurse-submodules https://github.com/planet-6/colorgrade.git
cd colorgrade
cmake -S . -B build
cmake --build build --target install_dev
```

Already cloned without submodules: `git submodule update --init --recursive`
(the FFGL SDK in `vendor/ffgl` comes in that way).

`install_dev` **symlinks** the built bundle into
`~/Documents/Resolume/Extra Effects/` (add that folder in Arena's Preferences,
or change `scripts/install_dev.sh`), so the next build is live without
reinstalling. In Resolume: *Preferences → Video I/O/Effects → rescan effects*,
or restart Arena. The development build reads the shader from `shaders/` in
the source tree when an instance loads, so after editing
`shaders/colorgrade.frag` remove and re-add the effect.

No build type is set by default, so it builds unoptimised unless you pass
`-DCMAKE_BUILD_TYPE=Release`.

The test suite runs offscreen, with no Resolume and no window:
`tools/run_tests.sh`.

### Making a release

```sh
scripts/make_release.sh v1.0.0        # --skip-tests, --allow-dirty
```

Refuses a working tree with uncommitted changes (other than `CLAUDE.md`)
unless `--allow-dirty`. Builds from scratch in its own `build-release/` (never
touches `build/`): Release, universal arm64 + x86_64, macOS 11+, with the
shaders copied into the bundle's `Contents/Resources`
(`-DCOLORGRADE_BUNDLE_SHADERS=ON`) instead of read from the source tree. It
ad-hoc signs and verifies the bundle, runs `tools/run_tests.sh` plus
`tools/load_bundle.cpp` (loads the finished bundle like a host, both
architectures), writes the zip (bundle, `Install.command`, `INSTALL.txt`,
`USER_GUIDE.txt`), `SHA256SUMS` and `RELEASE_NOTES.md` to `dist/<version>/`,
then extracts the zip with both `ditto` and `unzip` and checks it again. The
version must match `project(VERSION)` in `CMakeLists.txt`. Tagging and
publishing the GitHub release stay manual. The texts that go into the zip
live in `release/`.

## Using it


Reads nothing off disk and knows nothing about slices, so it can sit on a clip,
a layer, a group or the composition. Fifteen parameters, in the same order as
Premiere's Lumetri → Basic Correction panel, with the same names, the same
ranges and the same directions, so a grade can be read off one and dialled into
the other:

| Parameter | Range | Default | |
|---|---|---|---|
| **Saturation** | 0 – 200 % | 100 | Global. |
| **Vibrance** | −100 – +100 | 0 | Saturation weighted towards the pixels that have least of it, so skin does not go first. |
| **Exposure** | −2 – +2 EV | 0 | Stops, in linear light. |
| **Contrast** | −100 – +100 | 0 | Pivots on middle grey, so it does not also change brightness. |
| **Highlights / Shadows** | −100 – +100 | 0 | The two broad, overlapping tone zones. |
| **Whites** | −100 – +100 | 0 | Where the whites clip. Only touches roughly the top 50 levels. |
| **Blacks** | −100 – +100 | 0 | Where the blacks clip — a lift, not a gain, so it can actually move pure black. Right washes the shadows out, left crushes them. |
| **Gamma** | 0.5 – 1.5 | 1.0 | Midtone lift on the output signal, the processor kind of gamma. Above 1 brightens. Not a Lumetri control. |
| **R / G / B Gain** | 50 – 150 % | 100 | Per-channel gain on linear light — the same control an LED processor calls channel gain, for when the white on the wall does not match. Not a Lumetri control. |
| **Mix** | 0 – 100 % | 100 | Blend with the untouched original. At 0 the output is bit-exact. |
| **Dither** | on/off | on | ±0.5 LSB of triangular noise, applied last. Resolume is 8-bit, and without this a lifted gradient, a sky or smoke bands visibly. |
| **Bypass** | on/off | off | Bit-exact passthrough, for A/B during a show. |

There is deliberately **no white balance** here — no Temperature, no Tint. The
material going to the wall is already balanced; R/G/B Gain covers the case
where the wall is not.

Every slider's neutral value sits at the **centre** of its travel (Mix aside),
and the ends are settings that still produce a usable picture. That is
deliberate: a Resolume parameter is dragged, not typed, so a wider range buys
nothing except a coarser mouse.

All fifteen animate and map to MIDI/OSC like any other Resolume parameter.
At the defaults the effect is a bit-exact passthrough (with Dither off), so it
can sit in a chain doing nothing until you need it.

Cost is about **1.4 % of a 60 fps frame at 1080p** (6 % at 4K) for a full
grade, and an instance with nothing set costs no more than a plain texture
copy — it returns the frame untouched without running the pipeline at all.

`tools/run_tests.sh` runs the whole colour pipeline offscreen — no
Resolume, no window — and compares the real shader against an independent
Python model of the same maths to within one 8-bit level.
`tools/bench.cpp` measures the per-frame cost the same way.

`CLAUDE.md` holds the reasoning behind the implementation and the traps found
on the way; `SPEC.md` is the original specification, from which the plugin
deliberately departs in a few places (listed in `CLAUDE.md`).
