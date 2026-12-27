#!/usr/bin/env bash
#
# Make a Debian or Ubuntu package of the desktop app. Run from the repository
# root after building it:
#
#   make ardopb
#   cmake -S desktop -B desktop/build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build desktop/build
#   PAT=path/to/pat PAT_SOURCE=path/to/pat/source tools/package-desktop-deb.sh dist
#
# It uses the distribution's Qt, so it installs on the release it was built on
# and later ones. The modem and Pat go in a private folder, out of the way of
# the `pat` package.

set -euo pipefail

OUT=$(realpath -m "${1:-dist}")
: "${PAT:?set PAT to the Linux pat program}"
: "${PAT_SOURCE:?set PAT_SOURCE to the source of Pat}"
PAT=$(realpath "$PAT")
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
VERSION=$(sed -n 's/^project(better-ardop VERSION \([0-9.]*\).*/\1/p' "$ROOT/desktop/CMakeLists.txt")
ARCH=$(dpkg --print-architecture)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
chmod 755 "$WORK"

PKG="$WORK/debian/better-ardop"
LIB="$PKG/usr/lib/better-ardop"
DOC="$PKG/usr/share/doc/better-ardop"
install -Dm755 -s "$ROOT/desktop/build/better-ardop" "$LIB/better-ardop"
install -Dm755 -s "$ROOT/ardopb" "$LIB/ardopb"
install -Dm755 "$PAT" "$LIB/pat"
install -d "$PKG/usr/bin"
ln -s ../lib/better-ardop/better-ardop "$PKG/usr/bin/better-ardop"
install -Dm644 "$ROOT/desktop/linux/better-ardop.desktop" "$PKG/usr/share/applications/better-ardop.desktop"
install -Dm644 "$ROOT/desktop/icons/app.svg" "$PKG/usr/share/icons/hicolor/scalable/apps/better-ardop.svg"
install -d "$DOC"
"$ROOT/tools/collect-licenses.py" --pat "$PAT" --pat-source "$PAT_SOURCE" "$DOC/copyright"
install -d "$LIB/licenses"
ln -s ../../../share/doc/better-ardop/copyright "$LIB/licenses/licenses.txt"   # For Help > About.
chmod 644 "$DOC/copyright"

printf 'Source: better-ardop\nPackage: better-ardop\nArchitecture: any\n' > "$WORK/debian/control"
DEPENDS=$(cd "$WORK" && dpkg-shlibdeps -O debian/better-ardop/usr/lib/better-ardop/{better-ardop,ardopb} \
	| sed 's/^shlibs:Depends=//')

mkdir "$PKG/DEBIAN"
cat > "$PKG/DEBIAN/control" <<C
Package: better-ardop
Version: $VERSION
Architecture: $ARCH
Maintainer: Better ARDOP <https://github.com/ckoval7/better-ardop>
Section: hamradio
Priority: optional
Installed-Size: $(du -sk "$PKG/usr" | cut -f1)
Depends: $DEPENDS, qt6-qpa-plugins, libqt6svg6
Recommends: libasound2t64 | libasound2
Homepage: https://github.com/ckoval7/better-ardop
Description: Winlink mail over HF radio with ARDOP
 A mail program for Winlink that works over a radio. It includes the ARDOP
 modem and the Pat Winlink client, and runs both for you.
 .
 It works with Thetis, with Icom, Kenwood and Yaesu radios, and with any other
 radio that flrig controls.
C
mkdir -p "$OUT"
dpkg-deb --root-owner-group --build "$PKG" "$OUT/better-ardop_${VERSION}_$ARCH.deb"
