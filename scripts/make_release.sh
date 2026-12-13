#!/bin/bash
# Pripravi datoteke za GitHub izdajo (ne ustvari izdaje, oznake ali commita).
#
#   scripts/make_release.sh v1.0.0 [--skip-tests] [--allow-dirty]
#
# Kaj naredi:
#   0. zavrne umazano delovno drevo (razen CLAUDE.md, ki ne vpliva na izdelek),
#      razen z --allow-dirty
#   1. build-release/ izbriše in zgradi na novo: Release, univerzalno
#      arm64 + x86_64, macOS 11+, shaderji v bundlu (COLORGRADE_BUNDLE_SHADERS=ON).
#      Razvojne mape build/ se ne dotakne, ker je njen bundle lahko symlinkan v Areno.
#   2. ad-hoc podpis, preverba (lipo -archs, codesign --verify --deep --strict)
#   3. testi (tools/run_tests.sh nad build-release in tools/load_bundle.cpp nad
#      izdelanim bundlom, za obe arhitekturi), razen z --skip-tests
#   4. dist/<version>/: ColorGrade-<version>-macOS.zip (bundle, Install.command,
#      INSTALL.txt, USER_GUIDE.txt), SHA256SUMS, RELEASE_NOTES.md
#   5. zip razpakira z ditto IN z navadnim unzip in preveri, kar dobi uporabnik
#
# Različica mora biti enaka project(VERSION) v CMakeLists.txt, z "v" spredaj.
set -euo pipefail

usage() {
	echo "usage: $0 <version, e.g. v1.0.0> [--skip-tests] [--allow-dirty]" >&2
	exit 2
}

VERSION=""
RUN_TESTS=1
ALLOW_DIRTY=0
for arg in "$@"; do
	case "$arg" in
	--skip-tests) RUN_TESTS=0 ;;
	--allow-dirty) ALLOW_DIRTY=1 ;;
	-h | --help) usage ;;
	-*) usage ;;
	*)
		[ -z "$VERSION" ] || usage
		VERSION="$arg"
		;;
	esac
done
[ -n "$VERSION" ] || usage
[[ "$VERSION" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || {
	echo "version must look like v1.2.3, got '$VERSION'" >&2
	exit 2
}

REPO="$(cd "$(dirname "$0")/.." && pwd)"
cd "$REPO"

BUILD_DIR="$REPO/build-release"
DIST_DIR="$REPO/dist/$VERSION"
PKG_NAME="ColorGrade-$VERSION-macOS"
BUNDLE="$BUILD_DIR/ColorGrade.bundle"
# -j 4: na tem računalniku hkrati tečejo tudi drugi buildi.
JOBS="${JOBS:-4}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/cg-release.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
	echo "FAIL: $*" >&2
	exit 1
}

# Različica iz CMakeLists.txt je edini vir; oznaka izdaje se mora ujemati.
CMAKE_VERSION="$(sed -n 's/^project(ColorGrade VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)"
[ -n "$CMAKE_VERSION" ] || fail "cannot read project(ColorGrade VERSION ...) from CMakeLists.txt"
[ "v$CMAKE_VERSION" = "$VERSION" ] || fail "CMakeLists.txt says $CMAKE_VERSION, asked for $VERSION; bump project(VERSION) first"

[ -f vendor/ffgl/CMakeLists.txt ] || fail "vendor/ffgl is empty: git submodule update --init --recursive"

# Izdaja mora ustrezati commitu. CLAUDE.md je izvzet: so le zapiski in ne
# pridejo v izdelek. Neverzionirane datoteke štejejo (release/ gre v zip).
DIRTY="$(git status --porcelain --untracked-files=normal | grep -v -E '^.. CLAUDE\.md$' || true)"
if [ -n "$DIRTY" ]; then
	echo "Uncommitted changes:"
	echo "$DIRTY" | sed 's/^/  /'
	if [ "$ALLOW_DIRTY" -eq 1 ]; then
		echo "WARNING: --allow-dirty: the artifact will not match any commit."
	else
		fail "working tree is dirty; commit first or pass --allow-dirty"
	fi
fi

echo "=== 1. clean configure + build ($BUILD_DIR) ==="
rm -rf "$BUILD_DIR"
cmake -S . -B "$BUILD_DIR" \
	-DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
	-DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
	-DCOLORGRADE_BUNDLE_SHADERS=ON >/dev/null || fail "cmake configure failed"
# Izpis gre v datoteko: macOS opozarja na vsak klic zastarelega OpenGL API-ja.
# Ob napaki izpišemo napake ali konec dnevnika.
BUILD_LOG="$BUILD_DIR/release-build.log"
if ! cmake --build "$BUILD_DIR" --target ColorGrade -j "$JOBS" >"$BUILD_LOG" 2>&1; then
	grep -E "error" "$BUILD_LOG" | head -20 || tail -40 "$BUILD_LOG"
	fail "build failed, full log: $BUILD_LOG"
fi
[ -f "$BUNDLE/Contents/MacOS/ColorGrade" ] || fail "build did not produce $BUNDLE"
echo "  built $BUNDLE"

PLIST="$BUNDLE/Contents/Info.plist"
SHORT="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$PLIST")" || fail "no CFBundleShortVersionString"
LONG="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' "$PLIST")" || fail "no CFBundleVersion"
[ "$SHORT" = "$CMAKE_VERSION" ] && [ "$LONG" = "$CMAKE_VERSION" ] ||
	fail "Info.plist has $SHORT / $LONG, expected $CMAKE_VERSION"
for f in colorgrade.vert colorgrade.frag; do
	cmp -s "shaders/$f" "$BUNDLE/Contents/Resources/$f" || fail "$f missing or stale in the bundle's Resources"
done
# Bundle za izdajo ne sme vsebovati poti s tega računalnika (npr. uhajajoč
# COLORGRADE_SHADER_DIR). strings najprej v datoteko: grep -q v cevi bi pod
# pipefail lahko zaradi SIGPIPE spregledal zadetek.
strings "$BUNDLE/Contents/MacOS/ColorGrade" >"$WORK/strings.txt" || fail "strings failed"
if grep -n "/Users/" "$WORK/strings.txt"; then
	fail "the binary contains a /Users/ path (see above)"
fi

echo "=== 2. sign + verify ==="
codesign --force --sign - --timestamp=none "$BUNDLE" || fail "codesign (ad-hoc) failed"
verify_bundle() {
	local b="$1" archs
	archs="$(lipo -archs "$b/Contents/MacOS/ColorGrade" 2>&1)" || fail "lipo -archs failed for $b: $archs"
	echo "  archs: $archs"
	[[ " $archs " == *" arm64 "* && " $archs " == *" x86_64 "* ]] || fail "not universal ($archs): $b"
	codesign --verify --deep --strict --verbose=2 "$b" >"$WORK/codesign.txt" 2>&1 || {
		cat "$WORK/codesign.txt" >&2
		fail "codesign --verify failed for $b"
	}
	sed 's/^/  /' "$WORK/codesign.txt"
}
verify_bundle "$BUNDLE"
MINOS="$(otool -l -arch arm64 "$BUNDLE/Contents/MacOS/ColorGrade" | awk '/minos/ {print $2; exit}')"
echo "  minimum macOS (arm64 slice): $MINOS"

run_load_bundle() {
	local b="$1"
	if [ ! -x "$WORK/load_bundle" ]; then
		c++ -std=c++17 -O2 -arch arm64 -arch x86_64 -mmacosx-version-min=11.0 \
			-o "$WORK/load_bundle" tools/load_bundle.cpp -framework OpenGL 2>/dev/null ||
			fail "cannot build tools/load_bundle.cpp"
	fi
	"$WORK/load_bundle" "$b" || fail "load_bundle (arm64) failed for $b"
	if arch -x86_64 /usr/bin/true 2>/dev/null; then
		arch -x86_64 "$WORK/load_bundle" "$b" || fail "load_bundle (x86_64) failed for $b"
	else
		echo "  (Rosetta not installed: x86_64 slice not loaded)"
	fi
}

if [ "$RUN_TESTS" -eq 1 ]; then
	echo "=== 3. tests ==="
	CG_BUILD_DIR="$BUILD_DIR" tools/run_tests.sh || fail "tools/run_tests.sh failed"
	echo
	run_load_bundle "$BUNDLE"
else
	echo "=== 3. tests skipped (--skip-tests) ==="
fi

echo "=== 4. package ($DIST_DIR) ==="
rm -rf "$DIST_DIR"
STAGE="$WORK/stage/$PKG_NAME"
mkdir -p "$STAGE" "$DIST_DIR"
ditto "$BUNDLE" "$STAGE/ColorGrade.bundle"
for f in INSTALL.txt USER_GUIDE.txt; do
	sed "s/@VERSION@/$VERSION/g" "release/$f" >"$STAGE/$f"
done
cp release/Install.command "$STAGE/Install.command"
chmod 755 "$STAGE/Install.command"
sed "s/@VERSION@/$VERSION/g" release/RELEASE_NOTES.md >"$DIST_DIR/RELEASE_NOTES.md"
# Brez razširjenih atributov (com.apple.provenance ipd.): ditto bi jih sicer
# zapisal kot ._* datoteke, ki jih navaden unzip pusti v bundlu, in podpis
# potem ne velja več ("a sealed resource is missing or invalid").
xattr -cr "$STAGE"
(cd "$WORK/stage" && ditto -c -k --norsrc --noextattr --keepParent "$PKG_NAME" "$DIST_DIR/$PKG_NAME.zip") ||
	fail "ditto could not create the zip"
(cd "$DIST_DIR" && shasum -a 256 "$PKG_NAME.zip" >SHA256SUMS)

echo "=== 5. check the zip as a user would get it ==="
# Seznam najprej v datoteko (grep -q v cevi + pipefail = lažna napaka).
unzip -l "$DIST_DIR/$PKG_NAME.zip" >"$WORK/ziplist.txt" || fail "unzip -l failed"
if grep -E '(^| |/)\._' "$WORK/ziplist.txt"; then
	fail "the zip contains AppleDouble ._ entries (listed above)"
fi
grep -q " $PKG_NAME/Install.command$" "$WORK/ziplist.txt" || fail "zip is missing Install.command"
for how in ditto unzip; do
	dir="$WORK/check-$how"
	mkdir -p "$dir"
	if [ "$how" = ditto ]; then
		ditto -x -k "$DIST_DIR/$PKG_NAME.zip" "$dir" || fail "ditto could not extract the zip"
	else
		unzip -q "$DIST_DIR/$PKG_NAME.zip" -d "$dir" || fail "unzip could not extract the zip"
	fi
	echo "  extracted with $how"
	for f in INSTALL.txt USER_GUIDE.txt Install.command; do
		[ -f "$dir/$PKG_NAME/$f" ] || fail "$how: $f missing"
	done
	[ -x "$dir/$PKG_NAME/Install.command" ] || fail "$how: Install.command is not executable"
	verify_bundle "$dir/$PKG_NAME/ColorGrade.bundle"
	if [ "$RUN_TESTS" -eq 1 ]; then
		run_load_bundle "$dir/$PKG_NAME/ColorGrade.bundle"
	fi
done
(cd "$DIST_DIR" && shasum -a 256 -c SHA256SUMS) || fail "SHA256SUMS does not match"

echo
echo "Release files for $VERSION:"
ls -l "$DIST_DIR"
echo
echo "Not done (by design): git tag, push, GitHub release. For example:"
echo "  gh release create $VERSION dist/$VERSION/$PKG_NAME.zip dist/$VERSION/SHA256SUMS \\"
echo "     --title \"Color Grade $VERSION\" --notes-file dist/$VERSION/RELEASE_NOTES.md"
