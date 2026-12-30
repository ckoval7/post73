#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
#
# Make an AppImage of the desktop app: one file that runs on most Linux systems
# without being installed. Run from the repository root after building the app, as
# for tools/package-desktop-deb.sh:
#
#   PAT=path/to/pat PAT_SOURCE=path/to/pat/source tools/package-appimage.sh dist
#
# It carries its own Qt, so it needs only a glibc as new as that of the system it
# is built on. NAME=0.5.0-rc.1 replaces the version in the file name.

set -euo pipefail

OUT=$(realpath -m "${1:-dist}")
: "${PAT:?set PAT to the Linux pat program}"
: "${PAT_SOURCE:?set PAT_SOURCE to the source of Pat}"
PAT=$(realpath "$PAT")
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
VERSION=$(sed -n 's/^project(post73 VERSION \([0-9.]*\).*/\1/p' "$ROOT/desktop/CMakeLists.txt")
NAME=${NAME:-$VERSION}
ARCH=$(uname -m)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# Fixed versions, checked, because they end up beside or inside what people run.
case $ARCH in
x86_64)
	SUMS="c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d  linuxdeploy
15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724  linuxdeploy-plugin-qt
ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0  appimagetool" ;;
aarch64)
	SUMS="620095110d693282b8ebeb244a95b5e911cf8f65f76c88b4b47d16ae6346fcff  linuxdeploy
bf1c24aff6d749b5cf423afad6f15abd4440f81dec1aab95706b25f6667cdcf1  linuxdeploy-plugin-qt
f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158  appimagetool" ;;
*) echo "No AppImage tools for $ARCH"; exit 1 ;;
esac
mkdir "$WORK/tools"
cd "$WORK/tools"
get() {
	local name=$1 repo=$2 tag=$3
	curl -sSfL --proto '=https' --retry 3 -o "$name" \
		"https://github.com/$repo/releases/download/$tag/$name-$ARCH.AppImage"
}
get linuxdeploy linuxdeploy/linuxdeploy 1-alpha-20251107-1
get linuxdeploy-plugin-qt linuxdeploy/linuxdeploy-plugin-qt 1-alpha-20250213-1
get appimagetool AppImage/appimagetool 1.9.1
sha256sum -c --quiet <<< "$SUMS"
chmod +x ./*
export APPIMAGE_EXTRACT_AND_RUN=1 PATH="$WORK/tools:$PATH"   # No FUSE in a container.

# The small program at the front of every AppImage, which opens the rest. The one
# in linuxdeploy is taken instead of letting appimagetool download today's. It also
# says where linuxdeploy's own updates are, so that is wiped.
SIZE=$(linuxdeploy --appimage-offset)
head -c "$SIZE" linuxdeploy > runtime
read -r OFFSET LENGTH < <(readelf -SW runtime | sed -n 's/.*\.upd_info *[A-Z]* *[0-9a-f]* \([0-9a-f]*\) \([0-9a-f]*\) .*/\1 \2/p')
dd if=/dev/zero of=runtime bs=1 seek=$((16#$OFFSET)) count=$((16#$LENGTH)) conv=notrunc status=none

APP="$WORK/AppDir"
BIN="$APP/usr/bin"
install -Dm755 "$ROOT/desktop/build/post73" "$BIN/post73"
install -Dm755 "$ROOT/ardopb" "$BIN/ardopb"
cd "$WORK"
# Qt opens this one itself, for https, so linuxdeploy doesn't see it. It has to match
# the libcrypto that does get copied.
SSL=$(ldconfig -p | sed -n 's/^\tlibssl\.so\.3 .* => //p' | head -n 1)
# Copies the libraries, and with each one its license from the system.
QMAKE=$(command -v qmake6) linuxdeploy --appdir "$APP" --plugin qt \
	-e "$BIN/post73" -e "$BIN/ardopb" -l "$SSL" \
	-d "$ROOT/desktop/linux/post73.desktop" -i "$ROOT/desktop/icons/app.svg" --icon-filename post73
# The first names Qt tries. Without them it takes the system's libssl, which may not work
# with the libcrypto in here.
ln -s libssl.so.3 "$APP/usr/lib/libssl.so"
ln -s libcrypto.so.3 "$APP/usr/lib/libcrypto.so"
install -Dm755 "$PAT" "$BIN/pat"

mkdir "$BIN/licenses"
"$ROOT/tools/collect-licenses.py" --pat "$PAT" --pat-source "$PAT_SOURCE" "$BIN/licenses/licenses.txt"
cp /usr/share/common-licenses/LGPL-3 "$BIN/licenses/qt-lgpl-3.txt"
cp /usr/share/common-licenses/GPL-3 "$BIN/licenses/gpl-3.txt"
SYSTEM=$(. /etc/os-release && echo "$PRETTY_NAME")
cat > "$BIN/licenses/README.txt" <<T
post73, ardopb, pat     licenses.txt, which also credits everyone whose work is inside them.
libQt6* and its plugins Qt, under the LGPL version 3: qt-lgpl-3.txt and gpl-3.txt.
                        You may replace these files with your own build of Qt: open the
                        AppImage with --appimage-extract.
Other libraries         usr/share/doc in the AppImage has the license of each.

The libraries are those of $SYSTEM, unchanged. Their source, by package:
https://sources.debian.org
T
for lib in libQt6Core libQt6Gui; do
	ls "$APP/usr/lib/$lib".so.6 > /dev/null
done
ls "$APP"/usr/lib/lib{ssl,crypto}.so.3 "$APP/usr/plugins/tls/libqopensslbackend.so" > /dev/null
ls "$APP"/usr/share/doc/libqt6core6*/copyright > /dev/null

mkdir -p "$OUT"
ARCH=$ARCH appimagetool --no-appstream --runtime-file "$WORK/tools/runtime" "$APP" "$OUT/Post73-$NAME-$ARCH.AppImage"
