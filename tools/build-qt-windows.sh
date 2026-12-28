#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
#
# Build the Qt that tools/build-desktop-windows.sh links the Windows app with.
#
#   tools/build-qt-windows.sh PREFIX
#
# It cross-builds the Qt of Ubuntu 24.04, from Ubuntu's own source packages, so
# that Qt matches the qt6-base-dev host tools there. licenses/README.txt in
# build-desktop-windows.sh names the same two versions.
# PREFIX/source gets the parts of the source that hold its licenses.
#
# Needs deb-src entries for apt, and the packages qt6-base-dev,
# qt6-base-dev-tools, g++-mingw-w64-x86-64-posix, dpkg-dev, cmake, ninja-build.

set -euo pipefail

PREFIX=$(realpath -m "${1:?usage: build-qt-windows.sh PREFIX}")
HOST=x86_64-w64-mingw32
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
cd "$WORK"

apt-get source -qq qt6-base=6.4.2+dfsg-21.1build5 qt6-svg=6.4.2-4ubuntu3

cat > toolchain.cmake <<T
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER $HOST-gcc-posix)
set(CMAKE_CXX_COMPILER $HOST-g++-posix)
set(CMAKE_RC_COMPILER $HOST-windres)
set(CMAKE_FIND_ROOT_PATH /usr/$HOST $PREFIX)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
T

common=(-G Ninja -DCMAKE_BUILD_TYPE=Release
	-DCMAKE_TOOLCHAIN_FILE="$WORK/toolchain.cmake" -DCMAKE_INSTALL_PREFIX="$PREFIX"
	-DQT_HOST_PATH=/usr -DQT_HOST_PATH_CMAKE_DIR="/usr/lib/$(uname -m)-linux-gnu/cmake"
	-DBUILD_SHARED_LIBS=ON -DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF)

# The distribution's source leaves out the wintab headers, which only tablets need.
# Everything else that is off is a part of Qt the app does not use.
cmake -S qt6-base-*/ -B base "${common[@]}" \
	-DFEATURE_tabletevent=OFF -DFEATURE_pkg_config=OFF -DFEATURE_dbus=OFF \
	-DFEATURE_sql=OFF -DFEATURE_testlib=OFF \
	-DFEATURE_openssl=OFF -DFEATURE_schannel=ON \
	-DINPUT_opengl=no -DFEATURE_vulkan=OFF
cmake --build base
cmake --install base

cmake -S qt6-svg-*/ -B svg "${common[@]}" -DCMAKE_PREFIX_PATH="$PREFIX"
cmake --build svg
cmake --install svg

mkdir -p "$PREFIX/source"
for module in base svg; do
	rm -rf "$PREFIX/source/qt6-$module"
	mkdir "$PREFIX/source/qt6-$module"
	cp -r qt6-$module-*/src qt6-$module-*/LICENSES "$PREFIX/source/qt6-$module/"
done
