#!/bin/sh
# The whole ColorGrade test suite, offscreen, with no Resolume and no window.
# Run from the ColorGrade/ directory:  tools/run_tests.sh
set -eu

cd "$(dirname "$0")/.."
BIN=/tmp/cg-tests
mkdir -p "$BIN"

echo "=== building tools ==="
# 2>/dev/null: macOS deprecated the whole OpenGL API in 10.14 and warns about
# every single call. The sibling plugins build with the same noise.
cc  -O2 -o "$BIN/glslcheck" tools/glslcheck.c -framework OpenGL 2>/dev/null
c++ -std=c++17 -O2 -o "$BIN/render" tools/render.cpp -framework OpenGL 2>/dev/null

# The parameter-table test links the real plugin against the built SDK, so it
# needs the plugin to have been configured/built at least once.
# CG_BUILD_DIR: katero build mapo uporabi (privzeto build). make_release.sh tu
# poda build-release, da testi ne posegajo v razvojni build.
FFGL=vendor/ffgl/source
BUILD_DIR="${CG_BUILD_DIR:-build}"
SDK="$BUILD_DIR/vendor-ffgl/libffgl-sdk.a"
if [ ! -f "$SDK" ]; then
	echo "  (building the FFGL SDK once, for the parameter test)"
	cmake -S . -B "$BUILD_DIR" >/dev/null
	cmake --build "$BUILD_DIR" >/dev/null 2>&1
fi
c++ -std=c++17 -O2 -o "$BIN/test_params" tools/test_params.cpp src/ColorGradePlugin.cpp "$SDK" \
	-I"$FFGL" -I"$FFGL/lib" -Isrc -DCOLORGRADE_SHADER_DIR='"shaders"' \
	-framework OpenGL -framework CoreFoundation 2>/dev/null

echo
echo "=== 1. the parameter table (no GL, no Resolume) ==="
# FIRST on purpose. This is the only test that looks at what the plugin tells
# the HOST, and the one class of bug the shader suite is structurally blind to.
"$BIN/test_params"

echo
echo "=== 2. shader compiles and links, uniforms present ==="
# The only tool that catches a LINK failure, which Resolume reports as nothing
# at all -- it just never calls ProcessOpenGL and the effect appears dead.
"$BIN/glslcheck" shaders

echo
echo "=== 3. shader vs the independent Python reference ==="
python3 tools/patches.py /tmp/cg_patches.raw >/dev/null
W=32
H=10
fail=0
compare_case() {
	desc="$1"
	shift
	env "$@" "$BIN/render" /tmp/cg_patches.raw $W $H /tmp/cg_gpu.raw shaders
	env "$@" python3 tools/reference.py /tmp/cg_patches.raw $W $H /tmp/cg_ref.raw
	printf '%-38s ' "$desc"
	python3 tools/compare.py /tmp/cg_gpu.raw /tmp/cg_ref.raw $W $H 1 gpu ref || fail=1
}
compare_case "neutral"                CG_MIX=1
compare_case "exposure +2"            CG_EXPOSURE=2
compare_case "exposure -1.5"          CG_EXPOSURE=-1.5
compare_case "contrast +60"           CG_CONTRAST=60
compare_case "contrast -60"           CG_CONTRAST=-60
compare_case "saturation 180%"        CG_SATURATION=1.8
compare_case "saturation 0%"          CG_SATURATION=0
compare_case "vibrance +80"           CG_VIBRANCE=80
compare_case "vibrance -80"           CG_VIBRANCE=-80
compare_case "gain 1.2 / 1.0 / 0.85"  CG_GAIN_R=1.2 CG_GAIN_B=0.85
compare_case "gain at both slider ends" CG_GAIN_R=1.5 CG_GAIN_G=0.5 CG_GAIN_B=1.5
compare_case "every slider at its end" CG_SATURATION=2 CG_VIBRANCE=100 CG_EXPOSURE=2 CG_CONTRAST=100 CG_HIGHLIGHTS=100 CG_SHADOWS=100 CG_WHITES=100 CG_BLACKS=100 CG_GAMMA=1.5 CG_GAIN_R=1.5 CG_GAIN_G=1.5 CG_GAIN_B=1.5
compare_case "every slider at its other end" CG_SATURATION=0 CG_VIBRANCE=-100 CG_EXPOSURE=-2 CG_CONTRAST=-100 CG_HIGHLIGHTS=-100 CG_SHADOWS=-100 CG_WHITES=-100 CG_BLACKS=-100 CG_GAMMA=0.5 CG_GAIN_R=0.5 CG_GAIN_G=0.5 CG_GAIN_B=0.5
compare_case "shadows +50, highlights -50" CG_SHADOWS=50 CG_HIGHLIGHTS=-50
compare_case "blacks -70, whites +70" CG_BLACKS=-70 CG_WHITES=70
compare_case "gamma 1.5 (slider max)" CG_GAMMA=1.5
compare_case "gamma 0.5 (slider min)" CG_GAMMA=0.5
compare_case "mix 50%"                CG_MIX=0.5 CG_EXPOSURE=1.5 CG_GAIN_B=1.3
compare_case "everything at once"     CG_GAIN_R=1.1 CG_GAIN_G=0.95 CG_GAIN_B=1.3 CG_EXPOSURE=0.7 CG_CONTRAST=45 CG_HIGHLIGHTS=-30 CG_SHADOWS=25 CG_WHITES=15 CG_BLACKS=-20 CG_GAMMA=1.4 CG_VIBRANCE=40 CG_SATURATION=1.3 CG_MIX=0.85

echo
echo "=== 4. shader properties (SPEC.md 5.2) ==="
python3 tools/properties.py "$BIN/render" shaders || fail=1

echo
if [ "$fail" -ne 0 ]; then
	echo "SUITE FAILED"
	exit 1
fi
echo "SUITE PASSED"
