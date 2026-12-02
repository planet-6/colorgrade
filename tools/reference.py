#!/usr/bin/env python3
"""Reference implementation of the ColorGrade pipeline, in Python.

Deliberately an INDEPENDENT implementation, written from SPEC.md rather than
translated from the shader: a reference that shares the shader's mistakes
proves nothing. Stdlib only (no numpy on this machine).

There is no white balance here because there is none in the plugin -- see
CLAUDE.md. R/G/B Gain is a plain per-channel multiply on linear light.

Dither is not implemented -- it is noise by definition, so the comparison runs
with it off.

Usage:
    reference.py <in.raw> <width> <height> <out.raw>
Parameters come from the same CG_* environment variables render.cpp reads, in
real units.
"""
import os
import sys

LUMA = (0.2126, 0.7152, 0.0722)

CONTRAST_STRENGTH = 0.6
ZONE_STOPS = 0.75
BLACK_LIFT = 0.010


def envf(name, fallback):
    v = os.environ.get(name)
    return float(v) if v is not None else fallback


# ---------------------------------------------------------------- transfer --
def srgb_to_linear(c):
    c = max(c, 0.0)
    return c / 12.92 if c < 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def linear_to_srgb(c):
    c = max(c, 0.0)
    return c * 12.92 if c < 0.0031308 else 1.055 * (c ** (1.0 / 2.4)) - 0.055


# ---------------------------------------------------------------- pipeline --
def is_neutral(p):
    """The shader's early out, mirrored: every slider at its neutral value."""
    return (p["saturation"] == 1.0 and p["vibrance"] == 0.0 and p["exposure"] == 0.0
            and p["contrast"] == 0.0 and p["highlights"] == 0.0 and p["shadows"] == 0.0
            and p["whites"] == 0.0 and p["blacks"] == 0.0 and p["gamma"] == 1.0
            and p["gain"] == (1.0, 1.0, 1.0))


def grade_pixel(src_rgb, params):
    """src_rgb: straight sRGB floats 0..1. Returns graded sRGB floats 0..1."""
    c = [srgb_to_linear(v) for v in src_rgb]
    c = [v * g for v, g in zip(c, params["gain"])]
    c = [max(v, 0.0) for v in c]

    e = 2.0 ** params["exposure"]
    c = [v * e for v in c]

    k = 2.0 ** (params["contrast"] / 100.0 * CONTRAST_STRENGTH)
    c = [0.18 * (max(v / 0.18, 1e-5) ** k) for v in c]

    L = sum(c[i] * LUMA[i] for i in range(3))
    lg = max(L, 0.0) ** (1.0 / 2.2)

    def smoothstep(a, b, x):
        t = min(max((x - a) / (b - a), 0.0), 1.0)
        return t * t * (3.0 - 2.0 * t)

    m_blk = 1.0 - smoothstep(0.00, 0.25, lg)
    m_shd = 1.0 - smoothstep(0.05, 0.60, lg)
    m_hil = smoothstep(0.40, 0.95, lg)
    m_wht = smoothstep(0.75, 1.00, lg)

    # Blacks is additive -- a multiply cannot move black. The other three are
    # local exposures.
    lift = params["blacks"] / 100.0 * BLACK_LIFT * m_blk
    c = [max(v + lift, 0.0) for v in c]

    for amount, mask in ((params["shadows"], m_shd),
                         (params["highlights"], m_hil), (params["whites"], m_wht)):
        f = 2.0 ** (amount / 100.0 * ZONE_STOPS * mask)
        c = [v * f for v in c]

    mx, mn = max(c), min(c)
    sat = (mx - mn) / mx if mx > 1e-5 else 0.0
    vb = params["vibrance"] / 100.0 * (1.0 - sat)
    lv = sum(c[i] * LUMA[i] for i in range(3))
    c = [lv + (v - lv) * (1.0 + vb) for v in c]
    c = [max(v, 0.0) for v in c]

    ls = sum(c[i] * LUMA[i] for i in range(3))
    c = [ls + (v - ls) * params["saturation"] for v in c]
    c = [max(v, 0.0) for v in c]

    graded = [linear_to_srgb(v) for v in c]

    g = params["gamma"]
    if abs(g - 1.0) > 1e-4:
        graded = [max(v, 0.0) ** (1.0 / max(g, 0.01)) for v in graded]

    # Clamped BEFORE the blend -- see the shader. Mixing an un-clamped value
    # makes Mix a no-op over most of its travel wherever the grade clips.
    graded = [min(max(v, 0.0), 1.0) for v in graded]

    m = params["mix"]
    out = [src_rgb[i] + (graded[i] - src_rgb[i]) * m for i in range(3)]
    return [min(max(v, 0.0), 1.0) for v in out]


def load_params():
    p = {
        "exposure": envf("CG_EXPOSURE", 0.0),
        "contrast": envf("CG_CONTRAST", 0.0),
        "highlights": envf("CG_HIGHLIGHTS", 0.0),
        "shadows": envf("CG_SHADOWS", 0.0),
        "whites": envf("CG_WHITES", 0.0),
        "blacks": envf("CG_BLACKS", 0.0),
        "gamma": envf("CG_GAMMA", 1.0),
        "vibrance": envf("CG_VIBRANCE", 0.0),
        "saturation": envf("CG_SATURATION", 1.0),
        "mix": envf("CG_MIX", 1.0),
        "bypass": envf("CG_BYPASS", 0.0),
    }
    p["gain"] = (envf("CG_GAIN_R", 1.0), envf("CG_GAIN_G", 1.0), envf("CG_GAIN_B", 1.0))
    return p


def render(data, width, height, params):
    out = bytearray(len(data))
    # Same three-way early out as the shader: bypass, mix 0, or nothing set.
    passthrough = (params["bypass"] > 0.5 or params["mix"] <= 0.0
                   or is_neutral(params))
    for i in range(width * height):
        o = i * 4
        a = data[o + 3]
        if passthrough:
            out[o:o + 4] = data[o:o + 4]
            continue
        if a > 0:
            af = a / 255.0
            # The shader's threshold is on the FLOAT alpha, > 0.0001, i.e. any
            # non-zero 8-bit alpha.
            src = [min(max((data[o + j] / 255.0) / af, 0.0), 1.0) for j in range(3)]
        else:
            src = [0.0, 0.0, 0.0]
        graded = grade_pixel(src, params)
        af = a / 255.0
        for j in range(3):
            out[o + j] = int(graded[j] * af * 255.0 + 0.5)
        out[o + 3] = a
    return bytes(out)


if __name__ == "__main__":
    in_path, width, height, out_path = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
    with open(in_path, "rb") as f:
        data = f.read()
    with open(out_path, "wb") as f:
        f.write(render(data, width, height, load_params()))
