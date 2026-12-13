#!/bin/bash
# Namesti ColorGrade.bundle v mapo Extra Effects za Resolume Arena.
# Uporabnik ga zažene z dvoklikom v Finderju (odpre se v Terminalu).
#
# Kaj naredi:
#   1. poišče ColorGrade.bundle v isti mapi kot ta skripta
#   2. ustvari "$HOME/Documents/Resolume Arena/Extra Effects", če manjka
#   3. opozori, če Arena teče (po namestitvi jo je treba znova zagnati)
#   4. novo kopijo skopira z ditto v začasno mapo v ciljni mapi, odstrani
#      karanteno in preveri podpis; šele nato starejšo kopijo premakne v Koš
#      (če macOS to zavrne, v "Replaced Plugins"; nikoli rm -rf zunaj ciljne
#      mape) in novo postavi na njeno mesto
#   5. če je bundle že v ciljni mapi (razpakirano tja), ga preveri na mestu
#   6. opozori na druge kopije v mapah, ki jih Arena pregleduje (config.xml)
#   7. izpiše povzetek in počaka na Enter, da okno ne izgine
#
# Sporočila uporabniku so v angleščini (javna izdaja), komentarji v slovenščini.
set -u

BUNDLE_NAME="ColorGrade.bundle"
TARGET_DIR="$HOME/Documents/Resolume Arena/Extra Effects"

# Na koncu (uspeh ali napaka) počakamo na Enter: okno Terminala, odprto z
# dvoklikom, bi se sicer lahko zaprlo, preden uporabnik prebere sporočilo.
wait_for_enter() {
	echo
	read -r -p "Press Enter to close this window." _ || true
}

die() {
	echo
	echo "INSTALL FAILED: $*"
	echo "You can still install by hand, see INSTALL.txt."
	wait_for_enter
	exit 1
}

# Vrne prosto ime "<mapa>/<ime> <čas>" (z dodano številko, če je zasedeno),
# sicer bi mv premaknil kopijo V obstoječo mapo z istim imenom.
unique_path() {
	local dir="$1" stamp dest n=1
	stamp="$(date +%Y%m%d-%H%M%S)"
	dest="$dir/$BUNDLE_NAME $stamp"
	while [ -e "$dest" ] || [ -L "$dest" ]; do
		n=$((n + 1))
		dest="$dir/$BUNDLE_NAME $stamp $n"
	done
	printf '%s\n' "$dest"
}

# Staro kopijo umakne, nikoli ne briše. Najprej mv v ~/.Trash; novejši macOS
# Terminalu brez Full Disk Access to lahko zavrne, zato je rezerva mapa
# "Replaced Plugins" zunaj vseh map z vtičniki. Brez Finderja/osascript, ker
# bi ta zahteval dovoljenje za Automation.
BACKUP_DIR="$HOME/Documents/Resolume Arena/Replaced Plugins"
move_old_copy() {
	local item="$1" dest
	if [ -d "$HOME/.Trash" ]; then
		dest="$(unique_path "$HOME/.Trash")"
		if mv "$item" "$dest" 2>/dev/null; then
			echo "  Moved the old copy to the Trash."
			return 0
		fi
	fi
	mkdir -p "$BACKUP_DIR" 2>/dev/null || return 1
	dest="$(unique_path "$BACKUP_DIR")"
	if mv "$item" "$dest" 2>/dev/null; then
		echo "  macOS did not allow moving the old copy to the Trash, so it was moved to:"
		echo "    $dest"
		echo "  You can delete it there."
		return 0
	fi
	return 1
}

# Mape, ki jih Arena dodatno pregleduje (Preferences > PluginDirectories v
# config.xml), po ena na vrstico. XML entitete se odkodirajo. Samo branje.
arena_plugin_dirs() {
	local cfg="$HOME/Documents/Resolume Arena/Preferences/config.xml"
	[ -f "$cfg" ] || return 0
	sed -n '/<ParamStrings name="PluginDirectories">/,/<\/ParamStrings>/p' "$cfg" |
		sed -n 's/.*<Value value="\([^"]*\)".*/\1/p' |
		sed -e 's/&quot;/"/g' -e "s/&apos;/'/g" -e 's/&lt;/</g' -e 's/&gt;/>/g' -e 's/&amp;/\&/g'
}

# Opozori na druge kopije (isto ime ali isti CFBundleIdentifier) v mapah, ki
# jih Arena pregleduje; Arena bi naložila dve. Ničesar ne spreminja.
warn_other_copies() {
	local installed_real="$1" ident="$2" dir b real id found=0
	while IFS= read -r dir; do
		[ -n "$dir" ] && [ -d "$dir" ] || continue
		while IFS= read -r b; do
			real="$b"
			if [ -d "$b" ]; then
				real="$(cd "$b" && pwd -P)"
			fi
			[ "$real" = "$installed_real" ] && continue
			id="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$b/Contents/Info.plist" 2>/dev/null || true)"
			if [ "$(basename "$b")" = "$BUNDLE_NAME" ] || { [ -n "$ident" ] && [ "$id" = "$ident" ]; }; then
				if [ "$found" -eq 0 ]; then
					echo
					echo "Warning: Resolume also scans another copy of Color Grade. Remove it, or"
					echo "Resolume may load the wrong version (this installer did not touch it):"
					found=1
				fi
				echo "  $b"
			fi
		done < <(find "$dir" -maxdepth 3 -name "*.bundle" -prune -print 2>/dev/null)
	done < <({ printf '%s\n' "$TARGET_DIR"; arena_plugin_dirs; } | awk '!seen[$0]++')
}

echo "Color Grade installer"
echo "====================="

HERE="$(cd "$(dirname "$0")" && pwd)" || die "cannot find the folder this installer is in."
SRC="$HERE/$BUNDLE_NAME"
[ -d "$SRC" ] || die "$BUNDLE_NAME was not found next to this installer ($HERE). Unzip the whole download first."

DEST="$TARGET_DIR/$BUNDLE_NAME"
echo "From: $SRC"
echo "To:   $DEST"
echo

# Arena prebere vtičnike le ob zagonu.
ARENA_RUNNING=0
if pgrep -x Arena >/dev/null 2>&1 || pgrep -f "Resolume Arena.*/Arena.app/" >/dev/null 2>&1; then
	ARENA_RUNNING=1
	echo "Note: Resolume Arena is running. It only loads effects at startup,"
	echo "      so restart it after the install."
	echo
fi

mkdir -p "$TARGET_DIR" || die "cannot create $TARGET_DIR"

# Odstrani karanteno in preveri podpis bundla na dani poti.
clear_and_verify() {
	local b="$1"
	# Karanteno doda brskalnik ob prenosu; ad-hoc podpisan, nenotariziran
	# bundle bi macOS brez tega blokiral.
	xattr -dr com.apple.quarantine "$b" 2>/dev/null || true
	if xattr -r "$b" 2>/dev/null | grep -q "com.apple.quarantine"; then
		echo "could not remove the download quarantine from $b"
		return 1
	fi
	if ! codesign --verify --deep --strict "$b" 2>/dev/null; then
		echo "the bundle's signature does not verify; download it again."
		return 1
	fi
	return 0
}

# Prave poti (pwd -P razreši symlinke in /private/tmp ipd.). Če je uporabnik
# razpakiral naravnost v Extra Effects, sta vir in cilj isti bundle: takrat
# ničesar ne premikamo, le očistimo karanteno in preverimo na mestu.
SRC_REAL="$(cd "$SRC" && pwd -P)"
TARGET_REAL="$(cd "$TARGET_DIR" && pwd -P)"
DEST_REAL=""
if [ -d "$DEST" ]; then
	DEST_REAL="$(cd "$DEST" && pwd -P)"
fi

if [ "$SRC_REAL" = "$DEST_REAL" ]; then
	echo "$BUNDLE_NAME is already in the Extra Effects folder; checking it in place."
	msg="$(clear_and_verify "$DEST")" || die "$msg"
	echo "  Removed the download quarantine."
	echo "  Signature verified."
else
	# Nova kopija gre najprej v začasno mapo ZNOTRAJ ciljne mape in se tam
	# preveri. Šele potem gre stara kopija v Koš, zato vsaka napaka pusti staro
	# kopijo na mestu. rm -rf le na tej začasni mapi, ki jo ustvarimo sami.
	STAGE="$(mktemp -d "$TARGET_DIR/.colorgrade-install.XXXXXX")" || die "cannot create a temporary folder in $TARGET_DIR"
	trap 'rm -rf "$STAGE"' EXIT
	ditto "$SRC" "$STAGE/$BUNDLE_NAME" || die "copying the bundle failed; nothing was changed."
	echo "  Copied $BUNDLE_NAME."
	msg="$(clear_and_verify "$STAGE/$BUNDLE_NAME")" || die "$msg Nothing was changed."
	echo "  Removed the download quarantine."
	echo "  Signature verified."

	# Stara kopija: lahko je mapa ali symlink (razvojna namestitev). V obeh
	# primerih jo premaknemo v Koš; symlink se premakne sam, cilj ostane.
	if [ -e "$DEST" ] || [ -L "$DEST" ]; then
		echo "An older $BUNDLE_NAME is already installed."
		move_old_copy "$DEST" || die "could not move the old copy out of the way; the old copy is still installed. Move $DEST to the Trash by hand and run the installer again."
	fi
	mv "$STAGE/$BUNDLE_NAME" "$DEST" || die "could not move the new copy into place. Copy $SRC to $TARGET_DIR by hand."
	rm -rf "$STAGE"
	trap - EXIT

	# Razpakirano v podmapo Extra Effects: Arena bi lahko videla dve kopiji.
	case "$SRC_REAL/" in
	"$TARGET_REAL"/*)
		echo
		echo "Note: the download was unzipped inside the Extra Effects folder."
		echo "      Delete the folder $(dirname "$SRC") so Resolume does not find two copies."
		;;
	esac
fi

INSTALLED_REAL="$(cd "$DEST" && pwd -P)"
IDENT="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$DEST/Contents/Info.plist" 2>/dev/null || true)"
warn_other_copies "$INSTALLED_REAL" "$IDENT"

VERSION="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$DEST/Contents/Info.plist" 2>/dev/null || echo "?")"
echo
echo "Installed Color Grade $VERSION in:"
echo "  $TARGET_DIR"
echo
if [ "$ARENA_RUNNING" -eq 1 ]; then
	echo "Restart Resolume Arena now (it is running and has not loaded the new version)."
else
	echo "Restart Resolume Arena (or start it) to load the effect."
fi
echo "Then find \"Color Grade\" in the Effects tab of the browser."
wait_for_enter
exit 0
