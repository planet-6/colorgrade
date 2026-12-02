# ColorGrade — live colour correction (macOS FFGL)

Lumetri → Basic Correction as one Resolume effect: white balance, tone and
colour, every parameter live, animatable and mappable to MIDI/OSC.

`SPEC.md` in this folder is the original specification. It was written against
Resolume's own Xcode project rather than this repo, and four of its
instructions are deliberately not followed — see "Where this departs from
SPEC.md" below. Where SPEC.md and this file disagree, **this file is what the
code does**.

## Why it exists

Colour going to the LED wall was being corrected on the video processor. That
bakes the correction into hardware, applies it to everything at once, and
cannot be touched mid-show. Here it is per clip, per layer, per group or per
composition, and it moves with a fader.

## Its own repository (since 2026-12-02)

ColorGrade was built as a folder of the Planet 6 Advanced Output plugins repo
(`~/Documents/resolume_plugin`, GitHub `planet-6/advanced-output-plugins`) and
was moved out into this one because it is not a slice plugin and has nothing to
do with the Sequence Editor. It now carries its own copies of what it used to
reach through `..`: the FFGL SDK (`vendor/ffgl` submodule, pinned to the same
commit), `cmake/Info.plist.in` and `scripts/install_dev.sh`. References below
to "the siblings", "root `CLAUDE.md`" or `../Chaser/` mean that repo.

## The odd one out among the Planet 6 plugins

Every other Planet 6 plugin (Chaser, Bumper, Random, Outliner, Tiler) reads
Resolume's Advanced Output geometry off disk and acts **per slice**. ColorGrade
reads nothing, knows nothing about slices, and touches every pixel the same
way. Consequences worth knowing:

- No `ScreenSetupParser`, no `SequenceFileParser`, no tinyxml2, no
  `SharedClock`, no `ColorParam.h`. `CMakeLists.txt` lists four source files
  and that is the whole plugin.
- Nothing about the Y-flip trap (`vec2( uv.x, 1.0 - uv.y )`) applies here.
  There is no composition-space coordinate to get wrong — the shader samples
  `uv * MaxUV` and nothing else.
- It works on a clip, a layer, a group and the whole composition **without any
  code for it**. Resolume offers any `FF_EFFECT` at all four levels itself.

## Where this departs from SPEC.md

1. **Build.** Standalone CMake project with its own `build/` and `install_dev`
   target, like the six siblings — not an Xcode target inside
   `FFGLPlugins.xcodeproj`. `install_dev.sh` **symlinks** into
   `~/Documents/Resolume/Extra Effects/`; SPEC.md's
   `~/Documents/Resolume Arena/Extra Effects/` is the wrong path for this
   machine. `xattr -dr com.apple.quarantine` is not needed for a locally built
   symlink (it is needed for a *downloaded* bundle, which is what SPEC.md was
   thinking of).
2. **No parameter groups.** Flat list, like Tiler and Outliner. SPEC.md asks
   for four collapsable groups; the user asked to be rid of those in Chaser
   because they render as sections you have to click open first.
3. ~~**`SetParamRange` converts nothing.**~~ **SPEC.md was right and this note
   was wrong.** It used to claim that FFGL always sends normalised 0–1 and that
   `SetParamRange` only changes what the host *prints*, so every parameter went
   through a `Normalize`/`Denormalize` pair. That is backwards. **A parameter
   registered with `SetParamRange` speaks real units in both directions**: the
   host displays the declared default, sends that same number to
   `SetFloatParameter`, and expects `GetFloatParameter` to return it.

   The proof is in the SDK, not in reasoning:
   `ffglqs::Plugin::AddParam( shared_ptr<ParamRange> )`
   (`vendor/ffgl/source/lib/ffglquickstart/FFGLPlugin.cpp`) passes
   `param->GetValue()` — the real value — straight into `SetParamInfo`, works
   around the 0–1 clamp by writing `defaultFloatVal` directly, and
   `ParamRange` carries a *separate* `GetNormalizedValue()` precisely because
   the stored value is not normalised. `ColorGradePlugin::AddRangedParam` does
   exactly the same thing.
4. **Dither goes after Mix, not before it.** SPEC.md §3.7 dithers, then
   blends. That halves the dither amplitude at Mix 50% — back under 1 LSB,
   which is where the banding it exists to hide comes straight back. Dither
   only means anything as the last operation before the 8-bit write. Bit
   exactness at Mix = 0 is preserved by suppressing dither there instead.

SPEC.md §5.2 also contradicts itself: it demands "all parameters at default →
output == input, bit-exact" while Dither defaults to **on**, which by
definition adds ±1 LSB. The suite asserts the useful half (defaults + dither
off → bit-exact) and separately that dither on stays within 1 LSB.

## Parameters (15, flat, in Lumetri's panel order)

| # | Name | Range | Default |
|---|---|---|---|
| 0 | Saturation | 0 – 200 % | 100 |
| 1 | Vibrance | −100 – +100 | 0 |
| 2 | Exposure | −2 – +2 EV | 0 |
| 3 | Contrast | −100 – +100 | 0 |
| 4 | Highlights | −100 – +100 | 0 |
| 5 | Shadows | −100 – +100 | 0 |
| 6 | Whites | −100 – +100 | 0 |
| 7 | Blacks | −100 – +100 | 0 |
| 8 | Gamma | 0.5 – 1.5 | 1.0 |
| 9 | R Gain | 50 – 150 % | 100 |
| 10 | G Gain | 50 – 150 % | 100 |
| 11 | B Gain | 50 – 150 % | 100 |
| 12 | Mix | 0 – 100 % | 100 |
| 13 | Dither | on/off | on |
| 14 | Bypass | on/off | off |

Every slider is `FF_TYPE_STANDARD`. Never `FF_TYPE_INTEGER` — Resolume draws
that as a `−`/`+` stepper with no draggable slider at all (root `CLAUDE.md` →
the Echoes note). Every one is registered through `AddRangedParam`, never with
a bare `SetParamInfo`/`SetParamRange` pair — see Traps 1.

**Panel order is parameter order in FFGL.** Inserting a parameter shifts every
index after it, and an instance saved by an older build comes back one slot out
of place. This list is fixed.

### There is no white balance, on purpose

Temperature and Tint were built first — Kim et al. Planckian cubics, CIE 1960
uv, a tint offset along the locus normal, CAT02 chromatic adaptation, a
carefully calibrated tint scale, the repo's only CPU colour maths and its own
unit-test binary — and then **removed at the user's request**: *"Tudi
whitebalance del daj vn. To ni relevantno za ta plugin."* The material going to
the wall is already balanced; what is actually wrong is the wall.

`src/WhiteBalance.{h,cpp}` and `tools/test_wb.cpp` are therefore **deleted, not
disabled**. If white balance is ever wanted back, restore those three files
from git history rather than writing them again — they were correct and they
are not cheap to rederive. Everything that made them tricky is recorded in this
file's history too, including the trap that a tint scale of 0.05 (SPEC.md's own
suggestion) pushes the white point off the spectral locus at warm temperatures,
where Z = (1−x−y)/y goes negative and the adaptation matrix explodes: a sweep
found a white channel of **−1001 at 2800 K, tint +55**.

**R/G/B Gain stayed**, because it is not white balance — it is the control the
LED processor itself offers, which is the whole reason this plugin exists. With
the matrix gone it is now a plain `vec3` multiply on linear light rather than a
row scale folded into a 3×3.

**Gamma** is the other non-Lumetri addition, for the same reason.

### Why the ranges are narrow, and why widening them is a regression

The first build shipped Exposure ±4 EV, Gain 0–200 %, Gamma 0.2–5.0,
Temperature in Kelvin (2000–12000), and Contrast/zones at a full stop per 100.
The user's verdict was that the values were "povsem off" and the sliders "čisto
preveliki" — and he was right on both counts, for two separate reasons:

1. **A Resolume parameter is a drag, not a typed number.** The range *is* the
   resolution. Over a ~200 px slider, ±4 EV means the smallest movement the
   mouse can make is already ~0.04 EV, and the correction actually wanted is a
   third of a stop. Halving a range doubles the fine control, for free.
2. **The numbers have to mean what Premiere's mean.** He grades in Lumetri and
   then reproduces it here, so every slider prints a number a Lumetri user
   already knows.

The rule the ranges now follow, and the one to keep:

> **The neutral value is at the centre of the travel, and both ends are
> settings a colourist would actually use.**

That holds for every parameter except Mix (neutral 100 % by definition). It is
why Gain is 50–150 % and not 0–200 % (0 % is a fault, not a grade) and why
Gamma is 0.5–1.5 and not 0.2–5.0 (which put neutral at 1/6 of the travel and
spent the top two thirds on values that only ever look broken).

Two constants in `colorgrade.frag` do the same job for the tone controls:
`kContrastStrength = 0.6` and `kZoneStops = 0.75`, so Contrast +100 is a 1.52×
gamma rather than 2×, and a zone slider at ±100 is ±0.75 stop rather than a
full one. **Changing either silently changes the meaning of every saved
value** — they are named constants in one place for that reason.

`tools/test_params.cpp` asserts the centre rule directly, so it cannot quietly
rot: every parameter except Mix must have its default at the midpoint of its
declared range.

## The colour pipeline, and why the order is what it is

```
un-premultiply → sRGB→linear → R/G/B gain → exposure
  → contrast (pivot 0.18) → blacks/shadows/highlights/whites
  → vibrance → saturation → linear→sRGB → gamma → mix → dither → re-premultiply
```

Everything from gain to saturation happens in **linear light**. Tone
work on gamma-encoded values is what makes shadows go muddy and highlights go
plastic.

- **Un-premultiply first.** Resolume feeds premultiplied colour. Without the
  divide, every keyed or faded edge tints as soon as Exposure moves — a
  coloured fringe that looks like a keying problem and is not.
- **The real sRGB transfer function**, linear segment and all, not
  `pow(x, 2.2)`. They differ by up to ~3/255 in the bottom of the range, which
  is where an IMAG feed lives and where banding shows first.
- **Contrast pivots on 0.18** so raising it does not also raise brightness.
- **Zone masks are built on gamma-coded luminance** so the zones land where the
  eye puts them, and they **overlap** (blacks 0–0.25, shadows 0.05–0.60,
  highlights 0.40–0.95, whites 0.75–1.00). Tight disjoint edges show as haloes
  on faces and smoke. If a halo ever appears, **widen these, never narrow
  them**.
- **Three of the four zones are local exposures (a multiply); Blacks is a
  lift (an addition).** Adding would wash colour towards grey the moment you
  lift the shadows, so Shadows/Highlights/Whites multiply. Blacks cannot:
  `0 * k == 0`, so a multiply can never move black, and its zone is exactly
  where the signal is smallest. As a multiply it moved the grey ramp by at
  most **5 levels** across the whole slider and pure black by **none** — which
  on screen read as *"Blacks does not work"*, and was the user's report. As a
  pedestal (`kBlackLift = 0.010` of linear light, about 25/255 encoded) it
  lifts pure black to a milky shadow at +100 and crushes everything under
  ~25/255 to true black at −100, which is what the control means anyway:
  Blacks sets where the black point clips. **Do not "unify" the four back into
  one loop.**
- **`graded` is clamped to 0–1 BEFORE the Mix**, not only after it. It is an
  un-clamped sRGB value — Exposure +2 on a mid grey reaches about 1.8 — so
  blending 50 % of it with the original still lands above 1.0 and looks
  identical to Mix 100 %. Measured on the broken version: grey 152 under
  Exposure +2 / Contrast +60 hit 255 at **Mix 25 %** and then sat there, so
  three quarters of the slider did nothing. Mix must always blend the original
  with what you actually *see* at 100 %.
- **Gamma is applied after the encode**, `out = in^(1/gamma)`, because it is
  the display/processor kind of gamma. Above 1 lifts the midtones, which is the
  direction every LED processor uses.

## Traps

1. **A ranged parameter's default must be in REAL UNITS, inside its own
   range** — and `SetParamInfo` will silently clamp it into 0–1 unless you
   write `defaultFloatVal` past the clamp. `AddRangedParam` is the only place
   a parameter may be registered; adding a bare `SetParamInfo` +
   `SetParamRange` pair reintroduces this.

   This is the worst bug this plugin has had, and it is worth knowing exactly
   why it hid. `Denormalize( Normalize( x ) )` returns `x`, so as long as the
   host echoed each declared default back unchanged, the round trip cancelled
   and everything looked correct — through a full offscreen suite and a round
   of in-Resolume testing. It only broke where a range could not round-trip:
   R Gain declared a default of `0.5` against a declared range of `50..150`,
   the host clamped that to `50`, sent `50` back as a real value, and
   `Denormalize( 50, 0.5, 1.5 )` produced a channel gain of **50.5×**. The
   symptom was the strongest possible one — dropping the effect on a clip and
   touching *nothing* blew the whole frame to white — and it is the reason
   `tools/test_params.cpp` exists and runs first.
2. **`SetFloatParameter` must never return `FF_FAIL`.** The SDK pushes every
   parameter's default into a fresh instance *before* `InitGL`, and deletes the
   whole instance the moment a setter fails — so one unexpected index means the
   effect never initialises, never renders, and logs nothing anywhere.
   `default:` logs and carries on. `SetTextParameter` is overridden for the same
   reason and nothing else.
3. **The panel works in per cent, the shader in multipliers.** Saturation,
   Mix and the three Gains are divided by 100 in `ProcessOpenGL` and nowhere
   else. `tools/render.cpp` sets the uniforms directly, so the harness speaks
   multipliers — that asymmetry is deliberate and is why `test_params` exists
   to cover the half the shader harness cannot see.
4. **Clamp before every `pow()`.** Adapting an extreme temperature legitimately
   drives an sRGB channel negative (that is what leaving the gamut means), and
   `pow()` of a negative is a NaN, and a NaN reaches the framebuffer as a black
   pixel.
5. **Shaders load from disk at `InitGL`,** which runs once per instance load.
   After any shader edit the effect must be removed and re-added in Resolume,
   or Resolume restarted.
6. **Bypass must be bit-exact**, including skipping the un-premultiply round
   trip and the dither. It is the A/B button during a show; an A/B that is not
   bit-exact is worse than useless.

## Verifying without Resolume

`tools/run_tests.sh`, from this directory. Everything is stdlib-only Python
plus two small C/C++ programs; there is no numpy on this machine and none is
needed.

| tool | what it settles |
|---|---|
| `test_params.cpp` | **the parameter table, which is what the host actually sees**: 15 parameters, every declared default equal to the value the plugin holds *and* inside its own declared range, both ends of every range surviving the host's round trip, neutral at the centre of every slider, and an unknown index ignored rather than failed. Links the real plugin against the built SDK, needs no GL context, and runs **first**. Verified against the bug it was written for: reintroducing R Gain's 0.5 default makes it fail three ways |
| `glslcheck.c` | headless CGL 4.1 core context: both stages compile, the program **links**, and all 15 uniforms exist. The link check is the important one — Resolume reacts to a link failure by silently never calling `ProcessOpenGL`, with nothing in any log |
| `render.cpp` | the real shader in a CGL + FBO, uniforms from `CG_*` environment variables so a sweep is a shell loop, `glReadPixels` to raw RGBA8. **8-bit target on purpose**: a float FBO would make banding and dither impossible to see |
| `patches.py` | the test image: all 256 grey levels, 24 ColorChecker patches, primaries/secondaries, and 15 partially transparent samples — written **premultiplied**, as a host would |
| `reference.py` | the same pipeline written independently from SPEC.md, not translated from the shader. A reference that shares the shader's mistakes proves nothing |
| `compare.py` | GPU vs reference, ±1 level, naming the worst samples by label rather than by index |
| `properties.py` | the SPEC.md §5.2 properties against the real shader, plus two SPEC.md never thought to ask for. **Every control must visibly change the image at both ends** (≥12 levels of peak change) — every other test here asserts what must *not* happen, and this is the only one that asserts a slider must *do* something, which is what the broken Blacks needed. And **Mix 50 % must be the exact midpoint** of Mix 0 and Mix 100, deliberately measured on a grade that *clips*, because on a grade that does not the broken version passed |
| `topng.py` | raw → PNG for eyeballing; forces alpha opaque, because a viewer showing white-on-transparent makes a correct render look empty |
| `bench.cpp` | what a frame actually costs, at three canvas sizes, against a bare texture copy as the floor. Two traps are baked into it — see "What it costs" below |

The suite currently passes with the GPU matching the independent reference to
**0 levels** on every case but one, which is 1. Two of the 19 comparison cases
put **every slider at one end at once**, which is only a meaningful test now
that the ends are values that still have to produce a picture.

**The shader harness is structurally blind to half the plugin.** It sets the
uniforms itself, so it can never disagree with the plugin about what a slider
means or what it defaults to — which is exactly how a 50.5× channel gain
shipped past a green suite. `test_params.cpp` covers that half; keep them
both.

### The verification pass, and what it found

After Blacks turned out to be broken the user asked for every remaining control
to be checked. Measured against a grey ramp, a ColorChecker and the alpha
patches, the directions and zones were all correct — Contrast pivots exactly on
level 118 (0.18 linear) in both directions, Exposure +1 EV is ×2 in linear to
within 8-bit rounding, Shadows peaks at level 64 and is gone by 160, Whites
touches only the top ~50 levels, Vibrance moves a sat-0.38 patch 11 levels
where Saturation moves it 15 but a sat-0.85 patch only 5 where Saturation moves
it 60, R Gain moves red alone, and a 50 %-alpha patch grades within 1 level of
its opaque twin under every grade tried.

It found **one more real bug** — the un-clamped Mix above — and one deliberate
property worth knowing:

- **Saturation works in linear light, so it changes apparent brightness.**
  Saturation 0 turns pure red (255,0,0) into grey **127**, not the ~54 a
  gamma-domain Rec.709 luma would give, because the *relative luminance* of
  sRGB red really is 0.2126 and 0.2126 encodes to 127. In the other direction
  Saturation 200 % drops a mid-red patch from an apparent 80 to 47, partly from
  the same effect and partly from channel clipping. This is physically correct
  and consistent with the rest of the pipeline, which is linear throughout; it
  is *not* what most NLE saturation sliders do, since they work on gamma-coded
  Y′. Left as is, flagged to the user. If it is ever changed, move Saturation
  and Vibrance to after `LinearToSrgb` rather than changing the weights.

Two results worth remembering rather than rediscovering:

- **The neutral round trip really is bit-exact** for all 256 grey levels —
  sRGB→linear→sRGB in float32 costs nothing. So "the image changed slightly
  when I added the effect at defaults" is a real bug report, not rounding.
- **Whites only touches roughly the top 50 levels**, peaking around 224/255
  (+27 at Whites +100, −24 at −100) and doing nothing at 192 or below. That is
  correct for a whites control, not a bug — it was checked when Blacks turned
  out to be one.
- **At Whites −100 the top of the grey ramp stops rising** (measured: 4 places
  where the next grey is one level lower, never more than one — it was 15
  before `kZoneStops` narrowed the zones to 0.75 stop). That is what
  crushing the whites all the way down means — the zone is a local exposure and
  at −100 it cancels the ramp's own slope. It is a flattening, not
  solarisation, and `properties.py` deliberately does not assert monotonicity
  there.

## What it costs, and what is left to optimise

`tools/bench.cpp`, M3 Pro, median of batched draws. The numbers that matter:

| | 1536×1024 | 1920×1080 | 3840×2160 |
|---|---|---|---|
| bare texture copy (the floor) | 0.109 ms | 0.161 ms | 0.619 ms |
| bypass, or nothing set | 0.114 ms | 0.167 ms | 0.637 ms |
| a real grade | 0.199 ms | 0.236 ms | 1.02 ms |

A full grade is **~1.4 % of a 60 fps frame at 1080p** and ~6 % at 4K, and about
0.12 ms per megapixel against 0.075 for doing nothing but moving the pixels.
Two thirds of the cost is bandwidth the host would pay for any effect at all.
**There is nothing here worth optimising further** — the colour maths adds
roughly 50 % on top of a texture copy and the whole thing is already close to
the floor.

The one optimisation that *was* worth doing is the early out at the top of the
shader: Bypass, Mix 0 and "every slider at its neutral value" all return the
input directly, so an idle instance left in a stack costs a texture copy rather
than a full grade — at 1080p, 0.167 ms instead of 0.236 ms. Every test in that
condition is on a **uniform**, so the whole frame takes one branch and there is
no divergence. It is computed in the shader rather than passed down as a flag
so that `render.cpp`, which knows nothing about the plugin, still exercises it.

Two measurement traps, both of which produced confidently wrong numbers first:

1. **Timing one draw between two `glFinish()` calls measures the sync, not the
   shader.** A single full-screen draw finishes faster than a CPU↔GPU round
   trip. The first version of the tool did this and reported the full grade as
   *faster than a bare texture copy*, with negative deltas — that impossibility
   is the tell. Batch 50 draws, sync once, divide.
2. **Then batching alone reported ~0.01 ms for a 4K grade**, i.e. about 230
   gigapixels a second. Apple GPUs are tile-based deferred renderers, so fifty
   identical opaque full-screen quads into the same attachment are
   hidden-surface-removed down to one. The fix is to **ping-pong** between two
   targets so each draw reads what the last one wrote — which is also exactly
   what Resolume does with a stack of effects, so it is the realistic case and
   not a trick.

And one optimisation that was tried and **measured as worthless**: replacing
the dither's `fract(sin(dot(...)))` hash with a multiply-and-fract hash using no
transcendentals came out at 0.209 ms against 0.208 ms at 1080p. This GPU has a
fast hardware `sin`. Dither in total costs about 0.028 ms at 1536×1024 — a sixth
of the active grade — and none of that sixth is the `sin`. The change was
reverted; don't spend it again.

## Build

```sh
git clone --recurse-submodules https://github.com/planet-6/colorgrade.git
cd colorgrade
cmake -S . -B build
cmake --build build --target install_dev
```

Then rescan effects in Resolume (Preferences → Video → restart is safest).

## Communication norms

Same as `Chaser/CLAUDE.md` in the Advanced Output plugins repo — the user writes in Slovenian, does all in-app
testing and reports back, and what he sees is ground truth while what he thinks
caused it is a hypothesis. For this plugin specifically: a colour complaint is
worth reproducing in `tools/` before touching the shader, because the harness
answers "is the maths wrong or is the panel doing something else" in one pass.
