# Color Grade

Live colour correction for **Resolume Arena on macOS**, as one FFGL 2.x effect:
Premiere's Lumetri → Basic Correction panel, parameter for parameter, plus
gamma and R/G/B gain for the LED processor's own controls. For matching
cameras during a show, and for correcting what goes to the wall without
touching the LED processor. Part of the Planet 6 tools; its slice-based
siblings live in
[planet-6/advanced-output-plugins](https://github.com/planet-6/advanced-output-plugins).

## Requirements

- **macOS** — the plugin builds a `.bundle`; `CMakeLists.txt` fails fast on
  anything else.
- **Xcode Command Line Tools** — `xcode-select --install`
- **CMake 3.21+** — `brew install cmake`
- **Resolume Arena or Avenue**

## Building

```sh
git clone --recurse-submodules https://github.com/planet-6/colorgrade.git
cd colorgrade
cmake -S . -B build
cmake --build build --target install_dev
```

Already cloned without submodules: `git submodule update --init --recursive`
(the FFGL SDK in `vendor/ffgl` comes in that way).

`install_dev` **symlinks** the built bundle into
`~/Documents/Resolume/Extra Effects/`, so the next build is live without
reinstalling. In Resolume: *Preferences → Video I/O/Effects → rescan effects*,
or restart Arena. The shader is read from disk when an instance loads, so after
editing `shaders/colorgrade.frag` remove and re-add the effect.

No build type is set by default, so it builds unoptimised unless you pass
`-DCMAKE_BUILD_TYPE=Release`.

The test suite runs offscreen, with no Resolume and no window:
`tools/run_tests.sh`.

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
