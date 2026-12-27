#!/usr/bin/env bash
#
# Cross-build the Windows desktop app on Linux and gather what it needs.
#
#   QT_WIN=/opt/qt-win PAT_EXE=path/to/pat.exe \
#   PAT_LICENSE=path/to/pat/LICENSE tools/build-desktop-windows.sh OUTDIR
#
# QT_WIN is what tools/build-qt-windows.sh makes.
# PAT_EXE comes from a Pat release, or `GOOS=windows CGO_ENABLED=0 go build`.
# PAT_LICENSE is the LICENSE file from Pat's source; its licence asks for it.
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
: "${PAT_LICENSE:?set PAT_LICENSE to the LICENSE file from the source of Pat}"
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
	-DCMAKE_TOOLCHAIN_FILE="$WORK/toolchain.cmake" -DCMAKE_PREFIX_PATH="$QT_WIN" \
	-DQT_HOST_PATH=/usr -DQT_HOST_PATH_CMAKE_DIR="/usr/lib/$(uname -m)-linux-gnu/cmake"
cmake --build "$WORK/desktop"

git clone -q "$ROOT" "$WORK/modem"
git -C "$ROOT" diff HEAD --binary | git -C "$WORK/modem" apply --allow-empty
make -C "$WORK/modem" -j"$(nproc)" ardopb.exe \
	CC="$HOST-gcc -D_POSIX_THREAD_SAFE_FUNCTIONS=200112L"

mkdir -p "$OUT/platforms" "$OUT/iconengines" "$OUT/imageformats"
cp "$WORK/desktop/better-ardop.exe" "$WORK/modem/ardopb.exe" "$OUT/"
cp "$PAT_EXE" "$OUT/pat.exe"
cp "$QT_WIN"/bin/Qt6{Core,Gui,Widgets,Network,Svg}.dll "$OUT/"
cp "$QT_WIN/plugins/platforms/qwindows.dll" "$OUT/platforms/"
cp "$QT_WIN/plugins/iconengines/qsvgicon.dll" "$OUT/iconengines/"
cp "$QT_WIN/plugins/imageformats/qsvg.dll" "$OUT/imageformats/"
for dll in libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll; do
	cp "$($HOST-g++-posix -print-file-name=$dll)" "$OUT/"
done
find "$OUT" \( -name '*.dll' -o -name 'better-ardop.exe' -o -name 'ardopb.exe' \) \
	-exec "$HOST-strip" {} +

mkdir -p "$OUT/licenses"
cp "$ROOT/LICENSE" "$OUT/licenses/better-ardop.txt"
cp "$PAT_LICENSE" "$OUT/licenses/pat.txt"
cp /usr/share/common-licenses/LGPL-3 "$OUT/licenses/qt-lgpl-3.txt"
cp /usr/share/common-licenses/GPL-3 "$OUT/licenses/gpl-3.txt"
cat > "$OUT/licenses/README.txt" <<'T'
better-ardop.exe, ardopb.exe   better-ardop.txt (https://github.com/ckoval7/better-ardop)
pat.exe                        pat.txt (https://github.com/la5nta/pat)
Qt6*.dll, qwindows, qsvg*      Qt, under the LGPL version 3: qt-lgpl-3.txt and gpl-3.txt.
                               Source, with Ubuntu's patches:
                               https://launchpad.net/ubuntu/noble/+source/qt6-base
                               https://launchpad.net/ubuntu/noble/+source/qt6-svg
                               You may replace these files with your own build of Qt.
libgcc, libstdc++              GCC runtime, under the GPL version 3 with the GCC Runtime
                               Library Exception: gpl-3.txt (https://gcc.gnu.org)
libwinpthread                  MIT licence (https://www.mingw-w64.org)
T
echo "Ready in $OUT"

# The installer goes beside the folder. The uninstaller removes exactly the
# files that were packed, so the list is made here.
if command -v makensis >/dev/null; then
	VERSION=$(sed -n 's/^project(better-ardop VERSION \([0-9.]*\).*/\1/p' "$ROOT/desktop/CMakeLists.txt")
	SETUP="$(dirname "$OUT")/better-ardop-$VERSION-setup.exe"
	(cd "$OUT"
	 find . -type f | sed 's|^\./||; s|/|\\|g; s|.*|Delete "$INSTDIR\\&"|'
	 find . -mindepth 1 -depth -type d | sed 's|^\./||; s|/|\\|g; s|.*|RMDir "$INSTDIR\\&"|'
	) > "$WORK/uninstall.nsh"
	(cd "$ROOT/desktop/windows"
	 makensis -V2 -DVERSION="$VERSION" -DFILES="$OUT" -DOUTFILE="$SETUP" \
		-DUNINSTALL_LIST="$WORK/uninstall.nsh" \
		-DKEEP_UNINSTALLER="$WORK/uninstall.exe" installer.nsi)
	# The release workflow signs the uninstaller and packs the installer again.
	if [ -n "${FOR_SIGNING:-}" ]; then
		mkdir -p "$FOR_SIGNING"
		cp "$WORK/uninstall.exe" "$WORK/uninstall.nsh" "$FOR_SIGNING/"
	fi
	echo "Installer: $SETUP"
fi
