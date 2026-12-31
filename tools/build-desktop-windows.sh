#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
#
# Cross-build the Windows desktop app on Linux and gather what it needs.
#
#   QT_WIN=/opt/qt-win PAT_EXE=path/to/pat.exe \
#   PAT_SOURCE=path/to/pat QT_SOURCE="path/to/qt6-base path/to/qt6-svg" \
#   tools/build-desktop-windows.sh OUTDIR
#
# QT_WIN is a shared build of qtbase and qtsvg for x86_64-w64-mingw32 (posix
# threads). tools/build-qt-windows.sh makes it on Ubuntu, and leaves the source
# trees that QT_SOURCE needs in its source/ folder.
# PAT_EXE comes from a Pat release, or `GOOS=windows CGO_ENABLED=0 go build`.
# PAT_SOURCE and QT_SOURCE are the source each was built from. The licenses of
# all that is shipped are gathered from there.
#
# NAME=0.6.0-rc.1 names a release. Without it the app is a development build and says
# so, with the commit.
#
# With FOR_SIGNING=DIR it also saves what .github/workflows/release.yml needs to
# pack the installer again around signed programs.
#
# The modem is built in its own copy of the tree, so the Linux objects in this
# one are left alone.

set -euo pipefail

OUT=$(realpath -m "${1:?usage: build-desktop-windows.sh OUTDIR}")
QT_WIN=${QT_WIN:-/opt/qt-win}
: "${PAT_EXE:?set PAT_EXE to pat.exe for Windows}"
PAT_EXE=$(realpath "$PAT_EXE")
: "${PAT_SOURCE:?set PAT_SOURCE to the source of Pat}"
: "${QT_SOURCE:?set QT_SOURCE to the source of qtbase and of qtsvg}"
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
HOST=x86_64-w64-mingw32
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

cat > "$WORK/toolchain.cmake" <<T
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER $HOST-gcc-posix)
set(CMAKE_CXX_COMPILER $HOST-g++-posix)
set(CMAKE_RC_COMPILER $HOST-windres)
set(CMAKE_FIND_ROOT_PATH /usr/$HOST $QT_WIN)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
T

cmake -S "$ROOT/desktop" -B "$WORK/desktop" -G Ninja -DCMAKE_BUILD_TYPE=Release \
	-DVERSION_NAME="${NAME:-}" \
	-DCMAKE_TOOLCHAIN_FILE="$WORK/toolchain.cmake" -DCMAKE_PREFIX_PATH="$QT_WIN" \
	-DQT_HOST_PATH=/usr -DQT_HOST_PATH_CMAKE_DIR="/usr/lib/$(uname -m)-linux-gnu/cmake"
cmake --build "$WORK/desktop"

git clone -q "$ROOT" "$WORK/modem"
git -C "$ROOT" diff HEAD --binary | git -C "$WORK/modem" apply --allow-empty
make -C "$WORK/modem" -j"$(nproc)" ardopb.exe \
	CC="$HOST-gcc -D_POSIX_THREAD_SAFE_FUNCTIONS=200112L"

mkdir -p "$OUT/platforms" "$OUT/iconengines" "$OUT/imageformats" "$OUT/tls"
cp "$WORK/desktop/post73.exe" "$WORK/modem/ardopb.exe" "$OUT/"
cp "$PAT_EXE" "$OUT/pat.exe"
cp "$QT_WIN"/bin/Qt6{Core,Gui,Widgets,Network,Svg,PrintSupport}.dll "$OUT/"
cp "$QT_WIN/plugins/platforms/qwindows.dll" "$OUT/platforms/"
cp "$QT_WIN/plugins/iconengines/qsvgicon.dll" "$OUT/iconengines/"
cp "$QT_WIN"/plugins/imageformats/{qsvg,qjpeg}.dll "$OUT/imageformats/"
cp "$QT_WIN/plugins/tls/qschannelbackend.dll" "$OUT/tls/"   # For https, in updates.cpp.
for dll in libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll; do
	cp "$($HOST-g++-posix -print-file-name=$dll)" "$OUT/"
done
find "$OUT" \( -name '*.dll' -o -name 'post73.exe' -o -name 'ardopb.exe' \) \
	-exec "$HOST-strip" {} +

mkdir -p "$OUT/licenses"
rm -f "$OUT"/licenses/*
QT_ARGS=()
for d in $QT_SOURCE; do QT_ARGS+=(--qt-source "$d"); done
"$ROOT/tools/collect-licenses.py" --pat "$PAT_EXE" --pat-source "$PAT_SOURCE" "${QT_ARGS[@]}" \
	"$OUT/licenses/licenses.txt"
cp /usr/share/common-licenses/LGPL-3 "$OUT/licenses/qt-lgpl-3.txt"
cp /usr/share/common-licenses/GPL-3 "$OUT/licenses/gpl-3.txt"
cp /usr/share/doc/mingw-w64-common/copyright "$OUT/licenses/mingw-w64.txt"
cp /usr/share/doc/gcc-mingw-w64-base/copyright "$OUT/licenses/gcc.txt"
grep -q "GCC RUNTIME LIBRARY EXCEPTION" "$OUT/licenses/gcc.txt"
cat > "$OUT/licenses/README.txt" <<'T'
post73.exe, ardopb.exe,        licenses.txt, which also credits everyone whose work
pat.exe                        is inside them.
Qt6*.dll, qwindows, qsvg*, qjpeg, qschannel*  Qt, under the LGPL version 3: qt-lgpl-3.txt and gpl-3.txt.
                               Work by others inside Qt is listed in licenses.txt.
                               Built from Ubuntu's source packages, unchanged:
                               https://launchpad.net/ubuntu/+source/qt6-base/6.4.2+dfsg-21.1build5
                               https://launchpad.net/ubuntu/+source/qt6-svg/6.4.2-4ubuntu3
                               You may replace these files with your own build of Qt.
libgcc, libstdc++              GCC runtime, under the GPL version 3 with the GCC Runtime
                               Library Exception: gpl-3.txt and gcc.txt (https://gcc.gnu.org)
libwinpthread                  mingw-w64.txt (https://www.mingw-w64.org)
T
echo "Ready in $OUT"

# The installer goes beside the folder. The uninstaller removes exactly the
# files that were packed, so the list is made here.
if command -v makensis >/dev/null; then
	NAME=$(cat "$WORK/desktop/version.txt")
	SETUP="$(dirname "$OUT")/post73-$NAME-setup.exe"
	(cd "$OUT"
	 find . -type f | sed 's|^\./||; s|/|\\|g; s|.*|Delete "$INSTDIR\\&"|'
	 find . -mindepth 1 -depth -type d | sed 's|^\./||; s|/|\\|g; s|.*|RMDir "$INSTDIR\\&"|'
	) > "$WORK/uninstall.nsh"
	(cd "$ROOT/desktop/windows"
	 makensis -V2 -DVERSION="${NAME%%-*}" -DNAME="$NAME" -DFILES="$OUT" -DOUTFILE="$SETUP" \
		-DUNINSTALL_LIST="$WORK/uninstall.nsh" \
		-DKEEP_UNINSTALLER="$WORK/uninstall.exe" installer.nsi)
	# The release workflow signs the uninstaller and packs the installer again.
	if [[ -n "${FOR_SIGNING:-}" ]]; then
		mkdir -p "$FOR_SIGNING"
		cp "$WORK/uninstall.exe" "$WORK/uninstall.nsh" "$FOR_SIGNING/"
	fi
	echo "Installer: $SETUP"
fi
