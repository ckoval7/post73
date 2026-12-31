#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
#
# Make a Debian or Ubuntu package of the desktop app. Run from the repository
# root after building it:
#
#   make ardopb
#   cmake -S desktop -B desktop/build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build desktop/build
#   PAT=path/to/pat PAT_SOURCE=path/to/pat/source tools/package-desktop-deb.sh dist
#
# The version is the one the app was built with. For 0.6.0-rc.1 the package says
# 0.6.0~rc.1, which 0.6.0 replaces.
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
NAME=$(cat "$ROOT/desktop/build/version.txt")
VERSION=${NAME/-/\~}
TAGLINE=$(sed -n 's/^set(TAGLINE "\(.*\)").*/\1/p' "$ROOT/desktop/CMakeLists.txt")
ARCH=$(dpkg --print-architecture)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
chmod 755 "$WORK"

PKG="$WORK/debian/post73"
LIB="$PKG/usr/lib/post73"
DOC="$PKG/usr/share/doc/post73"
install -Dm755 -s "$ROOT/desktop/build/post73" "$LIB/post73"
install -Dm755 -s "$ROOT/ardopb" "$LIB/ardopb"
install -Dm755 "$PAT" "$LIB/pat"
install -d "$PKG/usr/bin"
ln -s ../lib/post73/post73 "$PKG/usr/bin/post73"
install -Dm644 "$ROOT/desktop/linux/post73.desktop" "$PKG/usr/share/applications/post73.desktop"
install -Dm644 "$ROOT/desktop/icons/app.svg" "$PKG/usr/share/icons/hicolor/scalable/apps/post73.svg"
install -d "$DOC"
"$ROOT/tools/collect-licenses.py" --pat "$PAT" --pat-source "$PAT_SOURCE" "$DOC/copyright"
install -d "$LIB/licenses"
ln -s ../../../share/doc/post73/copyright "$LIB/licenses/licenses.txt"   # For Help > About.
chmod 644 "$DOC/copyright"

printf 'Source: post73\nPackage: post73\nArchitecture: any\n' > "$WORK/debian/control"
DEPENDS=$(cd "$WORK" && dpkg-shlibdeps -O debian/post73/usr/lib/post73/{post73,ardopb} \
	| sed 's/^shlibs:Depends=//')

mkdir "$PKG/DEBIAN"
cat > "$PKG/DEBIAN/control" <<C
Package: post73
Version: $VERSION
Architecture: $ARCH
Maintainer: Post73 <https://github.com/ckoval7/post73>
Section: hamradio
Priority: optional
Installed-Size: $(du -sk "$PKG/usr" | cut -f1)
Depends: $DEPENDS, qt6-qpa-plugins, libqt6svg6, libssl3t64 | libssl3
Recommends: libasound2t64 | libasound2, ca-certificates
Homepage: https://github.com/ckoval7/post73
Description: $TAGLINE
 A mail program for Winlink that works over a radio. It includes the ARDOP
 modem and the Pat Winlink client, and runs both for you.
 .
 It works with Thetis, with Icom, Kenwood and Yaesu radios, and with any other
 radio that flrig controls.
C
mkdir -p "$OUT"
dpkg-deb --root-owner-group --build "$PKG" "$OUT/post73_${NAME}_$ARCH.deb"   # GitHub changes a ~ in a file name.
