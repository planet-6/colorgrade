#!/usr/bin/env python3
"""Compare two raw RGBA8 buffers, naming the worst offenders.

    compare.py <a.raw> <b.raw> <width> <height> [tolerance] [labelA labelB]

Tolerance is in 8-bit levels and defaults to 1 (SPEC.md asks for 1/255).
Exits non-zero on any pixel outside it.
"""
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
import patches


def main():
    a_path, b_path = sys.argv[1], sys.argv[2]
    width, height = int(sys.argv[3]), int(sys.argv[4])
    tol = int(sys.argv[5]) if len(sys.argv) > 5 else 1
    name_a = sys.argv[6] if len(sys.argv) > 6 else "A"
    name_b = sys.argv[7] if len(sys.argv) > 7 else "B"

    with open(a_path, "rb") as f:
        a = f.read()
    with open(b_path, "rb") as f:
        b = f.read()
    if len(a) != len(b):
        print("FAIL  size mismatch: %d vs %d" % (len(a), len(b)))
        return 1

    labels = patches.labels()
    worst = 0
    offenders = []
    for i in range(width * height):
        o = i * 4
        d = max(abs(a[o + j] - b[o + j]) for j in range(4))
        if d > worst:
            worst = d
        if d > tol:
            label = labels[i] if i < len(labels) else "pixel%d" % i
            offenders.append((d, label, tuple(a[o:o + 4]), tuple(b[o:o + 4])))

    offenders.sort(reverse=True)
    for d, label, av, bv in offenders[:12]:
        print("      %-18s delta %d   %s %s vs %s %s" % (label, d, name_a, av, name_b, bv))
    if offenders:
        print("FAIL  %d of %d samples exceed +/-%d (worst %d)" % (len(offenders), width * height, tol, worst))
        return 1
    print("PASS  all %d samples within +/-%d (worst %d)" % (width * height, tol, worst))
    return 0


if __name__ == "__main__":
    sys.exit(main())
