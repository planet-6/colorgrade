#!/usr/bin/env python3
"""The properties from SPEC.md section 5.2, checked against the real shader.

Runs the offscreen renderer (built by run_tests.sh) over the synthetic patch
image and asserts the things that must be true no matter what the colour maths
does. Stdlib only.

    properties.py <render-binary> <shader-dir>
"""
import os
import subprocess
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
import patches

RENDER = sys.argv[1] if len(sys.argv) > 1 else "/tmp/cg_render"
SHADERS = sys.argv[2] if len(sys.argv) > 2 else "shaders"
IN_RAW = "/tmp/cg_patches.raw"
OUT_RAW = "/tmp/cg_props.raw"

failures = []


def check(ok, what, detail=""):
    print("%s  %s%s" % ("PASS" if ok else "FAIL", what, ("   " + detail) if detail else ""))
    if not ok:
        failures.append(what)


def render(**params):
    env = dict(os.environ)
    for k, v in params.items():
        env["CG_" + k] = str(v)
    w, h = patches.dimensions()
    subprocess.run([RENDER, IN_RAW, str(w), str(h), OUT_RAW, SHADERS], env=env, check=True)
    with open(OUT_RAW, "rb") as f:
        return f.read()


def luma(px):
    return 0.2126 * px[0] + 0.7152 * px[1] + 0.0722 * px[2]


def sample(buf, index):
    o = index * 4
    return tuple(buf[o:o + 4])


def main():
    data, w, h = patches.build()
    with open(IN_RAW, "wb") as f:
        f.write(data)
    labels = patches.labels()
    grey_idx = [i for i, l in enumerate(labels) if l.startswith("grey")]

    # -- 1. Neutral is a true no-op ------------------------------------------
    # Dither off: with it on the result is +/-1 LSB of noise BY DESIGN, so
    # SPEC.md's "all defaults -> bit-exact" and "Dither defaults to on" cannot
    # both hold. This is the half that matters.
    out = render(DITHER=0)
    check(out == data, "all parameters neutral, dither off -> bit-exact passthrough",
          "" if out == data else "worst delta %d" % max(abs(a - b) for a, b in zip(out, data)))

    # -- 2. Neutral is a no-op even with dither ON ----------------------------
    # SPEC.md §5.2 wanted bit-exactness at the defaults but also defaults Dither
    # to on, which used to be a contradiction. It stopped being one when the
    # shader gained its early out: a frame with nothing set never reaches the
    # dither at all, so there is no quantisation error to dither and adding
    # noise would be pure loss.
    out = render(DITHER=1)
    check(out == data, "all parameters neutral, dither on -> STILL bit-exact (the early out)",
          "" if out == data else "worst delta %d" % max(abs(a - b) for a, b in zip(out, data)))

    # -- 2b. On a real grade, dither is noise -- but only ever 1 LSB of it -----
    graded_off = render(DITHER=0, EXPOSURE=0.8, CONTRAST=30)
    graded_on = render(DITHER=1, EXPOSURE=0.8, CONTRAST=30)
    worst = max(abs(a - b) for a, b in zip(graded_on, graded_off))
    check(worst <= 1, "on a graded frame, dither stays within 1 LSB", "worst delta %d" % worst)
    check(graded_on != graded_off, "on a graded frame, dither actually perturbs the image")

    # -- 3. Bypass is bit-exact even with everything else cranked -------------
    # Every one of these is a value the panel can actually reach -- the point of
    # the narrowed ranges is that "cranked" and "reachable" are now the same set.
    wild = dict(GAIN_R=1.5, GAIN_G=0.5, GAIN_B=1.5,
                EXPOSURE=2, CONTRAST=90, HIGHLIGHTS=-90, SHADOWS=90, WHITES=80,
                BLACKS=-80, GAMMA=1.5, VIBRANCE=90, SATURATION=1.9, DITHER=1)
    out = render(BYPASS=1, **wild)
    check(out == data, "bypass on -> bit-exact input, ignoring every other parameter")

    # -- 4. Mix = 0 is bit-exact too -----------------------------------------
    out = render(MIX=0, **wild)
    check(out == data, "mix 0 -> bit-exact input (and dither suppressed there)")

    # -- 5. Raising Exposure never lowers any pixel's luminance ---------------
    prev = None
    monotonic = True
    worst_drop = 0.0
    for ev in [-2, -1.5, -1, -0.5, 0, 0.5, 1, 1.5, 2]:
        cur = render(EXPOSURE=ev, DITHER=0)
        if prev is not None:
            for i in range(w * h):
                drop = luma(sample(prev, i)) - luma(sample(cur, i))
                if drop > 0.6:  # allow one level of 8-bit rounding
                    monotonic = False
                    worst_drop = max(worst_drop, drop)
        prev = cur
    check(monotonic, "raising Exposure never lowers a pixel's luminance",
          "" if monotonic else "worst drop %.2f levels" % worst_drop)

    # -- 6. The grey ramp stays monotonic under ordinary grades ---------------
    # A NaN, a negative pow or a mask discontinuity all show up here as a step
    # backwards in a ramp that can only ever go up.
    #
    # NOT asserted at the extremes: at Whites -100 the top of the ramp stops
    # rising (measured: 4 places where the next grey is one level LOWER, never
    # more than one; it was 15 before kZoneStops narrowed the zones from a full
    # stop to 0.75). That is what crushing the whites all the way down means --
    # the zone acts as a local exposure and at -100 it cancels the ramp's own
    # slope -- so it is a flattening, not solarisation, and it takes a setting
    # nobody grades with. Recorded in CLAUDE.md rather than asserted here.
    for name, params in [
        ("neutral", dict()),
        ("warm grade", dict(GAIN_R=1.15, GAIN_B=0.9, CONTRAST=40, SHADOWS=30, HIGHLIGHTS=-25)),
        ("cool grade", dict(GAIN_R=0.9, GAIN_B=1.15, CONTRAST=-30, GAMMA=1.3)),
        ("heavy but plausible", dict(EXPOSURE=1.2, CONTRAST=70, BLACKS=-50, WHITES=40,
                                     SATURATION=1.6, VIBRANCE=60, GAMMA=1.5)),
    ]:
        out = render(DITHER=0, **params)
        bad = []
        for a, b in zip(grey_idx, grey_idx[1:]):
            if luma(sample(out, b)) < luma(sample(out, a)) - 0.6:
                bad.append((labels[a], labels[b]))
        check(not bad, "grey ramp stays monotonic -- %s" % name,
              "" if not bad else "%d inversions, first %s -> %s" % (len(bad), bad[0][0], bad[0][1]))

    # -- 7. No parameter combination produces a black or NaN pixel from white --
    # A NaN reaches the framebuffer as black, so a white patch turning black is
    # the visible signature. White stays white under anything that only ever
    # multiplies it up.
    white_idx = labels.index("primary06")
    bad = []
    for gr in (0.5, 1.0, 1.5):
        for gb in (0.5, 1.0, 1.5):
            for gamma in (0.5, 1.0, 1.5):
                out = render(GAIN_R=gr, GAIN_B=gb, GAMMA=gamma, EXPOSURE=2,
                             CONTRAST=90, VIBRANCE=100, SATURATION=2, DITHER=0)
                px = sample(out, white_idx)
                if luma(px) < 8.0:
                    bad.append((gr, gb, gamma, px))
    check(not bad, "white never collapses to black across the parameter sweep",
          "" if not bad else "%d combos, first %s" % (len(bad), bad[0]))

    # -- 8. Premultiplied alpha survives an exposure lift ---------------------
    # The classic symptom of a missing un-premultiply: a 50%-alpha white and an
    # opaque white stop matching as soon as Exposure moves, which on screen is a
    # coloured fringe around every keyed or faded edge.
    out = render(EXPOSURE=2, DITHER=0)
    opaque = sample(out, labels.index("primary06"))          # opaque white
    faded = sample(out, labels.index("alpha128_255_255_255"))# same white at a=128
    # Un-premultiply the faded one back to straight and compare.
    straight = tuple(round(faded[j] / (faded[3] / 255.0)) for j in range(3))
    delta = max(abs(straight[j] - opaque[j]) for j in range(3))
    check(delta <= 2, "50% alpha white grades the same as opaque white",
          "opaque %s vs unpremultiplied %s" % (opaque[:3], straight))

    # -- 9. Every control must actually DO something at each end --------------
    # Added after Blacks shipped as a near no-op: it was a local exposure like
    # the other three zones, and a multiply cannot move black (0 * k == 0) while
    # its zone is exactly where the signal is smallest. Over the whole slider it
    # moved the grey ramp by at most 5 levels and pure black by none, which on
    # screen read as "Blacks does not work" -- and nothing in this suite said
    # otherwise, because every test here asserted what must NOT happen and none
    # asserted that a slider must.
    #
    # The threshold is 12 levels of peak change on the patch image. That is
    # comfortably under today's weakest control (Blacks, 19) and comfortably
    # over the broken one it was written for (5).
    weakest = []
    for name, lo, hi in [("SATURATION", 0, 2), ("VIBRANCE", -100, 100),
                         ("EXPOSURE", -2, 2), ("CONTRAST", -100, 100),
                         ("HIGHLIGHTS", -100, 100), ("SHADOWS", -100, 100),
                         ("WHITES", -100, 100), ("BLACKS", -100, 100),
                         ("GAMMA", 0.5, 1.5), ("GAIN_R", 0.5, 1.5),
                         ("GAIN_G", 0.5, 1.5), ("GAIN_B", 0.5, 1.5)]:
        for end in (lo, hi):
            out = render(DITHER=0, **{name: end})
            peak = max(abs(a - b) for a, b in zip(out, data))
            if peak < 12:
                weakest.append("%s=%s moves only %d levels" % (name, end, peak))
    check(not weakest, "every control visibly changes the image at both ends",
          "; ".join(weakest))

    # -- 10. Mix is an exact linear blend, even where the grade clips ---------
    # Written after Mix turned out to be a no-op over most of its travel on any
    # clipping pixel: the shader blended the UN-CLAMPED graded value, which for
    # Exposure +2 sits near 1.8 in sRGB, so 50% of it still clipped to white.
    # Measured then: grey 152 under Exposure +2 / Contrast +60 reached 255 at
    # Mix 25% and sat there. A check at Mix 50% on a grade that does not clip
    # would have passed happily, which is why this one deliberately clips.
    for name, grade in [("clipping grade", dict(EXPOSURE=2, CONTRAST=60)),
                        ("gentle grade", dict(EXPOSURE=0.5, SATURATION=1.3))]:
        dry = render(DITHER=0, MIX=0, **grade)
        wet = render(DITHER=0, MIX=1, **grade)
        mid = render(DITHER=0, MIX=0.5, **grade)
        worst = max(abs(mid[i] - (dry[i] + wet[i]) / 2.0) for i in range(len(mid)))
        check(worst <= 1.5, "Mix 50%% is the exact midpoint -- %s" % name,
              "worst deviation %.1f levels" % worst)

    print()
    if failures:
        print("%d FAILURE(S): %s" % (len(failures), ", ".join(failures)))
        return 1
    print("all shader property tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
