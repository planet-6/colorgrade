# Color Grade @VERSION@

Live, Lumetri-style colour correction as one FFGL effect for **Resolume Arena
on macOS**. Premiere's Lumetri → Basic Correction panel, parameter
for parameter, plus gamma and R/G/B gain like an LED processor's own controls:
for matching cameras during a show and for correcting what goes to the LED
wall without touching the processor.

## Download

`ColorGrade-@VERSION@-macOS.zip` contains `ColorGrade.bundle` (universal:
Apple Silicon and Intel), `Install.command`, `INSTALL.txt` and
`USER_GUIDE.txt`. Checksum in `SHA256SUMS`.

1. Quit Resolume first.
2. Unzip and double-click `Install.command`. It copies the plugin to
   `~/Documents/Resolume Arena/Extra Effects/`, moves an older copy to the
   Trash (or to `~/Documents/Resolume Arena/Replaced Plugins/`) and removes
   the download quarantine. If macOS says it is not from an
   identified developer: System Settings > Privacy & Security > Open Anyway
   (on macOS 14 and older, right-click > Open also works). Allow Terminal
   access to the Documents folder if asked.

   Or by hand: copy `ColorGrade.bundle` to
   `~/Documents/Resolume Arena/Extra Effects/` and run
   ```sh
   xattr -dr com.apple.quarantine "$HOME/Documents/Resolume Arena/Extra Effects/ColorGrade.bundle"
   ```
   A custom plugin folder added in Arena's Preferences works too.
3. Start Resolume Arena and find **Color Grade** in the Effects tab.

## Controls

Fifteen parameters, in Lumetri's order and with Lumetri's names, ranges and
directions:

- **Saturation** 0-200 %, **Vibrance** ±100
- **Exposure** ±2 EV (linear light), **Contrast** ±100 (pivots on middle grey)
- **Highlights / Shadows / Whites / Blacks** ±100
- **Gamma** 0.5-1.5 and **R / G / B Gain** 50-150 % (processor-style, not in Lumetri)
- **Mix** 0-100 %, **Dither** (on by default, hides 8-bit banding), **Bypass** (bit-exact A/B)

Works on a clip, layer, group or the composition; every parameter animates and
maps to MIDI/OSC. At the defaults with Dither off it is a bit-exact
passthrough. A full grade costs about 1.4 % of a 60 fps frame at 1080p.

## Requirements

- macOS 11 or later, Apple Silicon or Intel
- Resolume Arena 7.3 or later

## Known limits

- **Not notarized.** The bundle is ad-hoc signed only, so macOS quarantines a
  downloaded copy and Resolume cannot load it until the quarantine is removed
  (`Install.command` does that; it is not notarized either, see step 2).
- macOS only; there is no Windows build.
- No white balance (Temperature/Tint) on purpose; R/G/B Gain covers an
  unbalanced wall.
- Saturation works in linear light, so it shifts apparent brightness more than
  most NLE saturation sliders.

Build from source: see the [README](https://github.com/planet-6/colorgrade#build-from-source-and-develop).
