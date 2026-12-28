#!/bin/sh
# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
#
# Check that a Linux download works on a clean system: a .deb installs, runs and
# uninstalls, and an AppImage runs. For a new container, as root, because that
# shows whether anything is missing:
#
#   docker run --rm -v "$PWD:/post73:ro" debian:13 \
#       /post73/tools/check-linux-package.sh /post73/dist/post73_0.5.0_amd64.deb

set -eu

FILE=${1:?usage: check-linux-package.sh FILE}
export DEBIAN_FRONTEND=noninteractive

install() {
	if command -v apt-get > /dev/null; then
		apt-get install -y -qq --no-install-recommends "$@" > /tmp/install.log 2>&1
	else
		dnf install -y -q --setopt=install_weak_deps=False "$@" > /tmp/install.log 2>&1
	fi || { cat /tmp/install.log; exit 1; }
}

if command -v apt-get > /dev/null; then
	apt-get update -qq
fi

case $FILE in
*.deb)
	install "$FILE"
	DIR=/usr/lib/post73
	APP=post73
	;;
*.AppImage)
	# What every desktop has, and an AppImage therefore leaves out.
	if command -v apt-get > /dev/null; then
		install libgl1 libegl1 libopengl0 libfontconfig1 libharfbuzz0b libx11-6 libx11-xcb1 libglib2.0-0
	else
		install libglvnd-glx libglvnd-egl libglvnd-opengl fontconfig freetype harfbuzz libX11 libX11-xcb glib2
	fi
	export APPIMAGE_EXTRACT_AND_RUN=1   # No FUSE in a container.
	(cd /tmp && "$FILE" --appimage-extract > /dev/null)
	DIR=/tmp/squashfs-root/usr/bin
	APP=$FILE
	;;
*) echo "$FILE: neither a .deb nor an AppImage"; exit 1 ;;
esac

# Before the test tools go in, which could bring something the package forgot.
if ldd "$DIR/post73" "$DIR/ardopb" | grep 'not found'; then exit 1; fi
"$DIR/ardopb" --version
"$DIR/pat" version
test -s "$DIR/licenses/licenses.txt"

if command -v apt-get > /dev/null; then
	install xvfb xauth xdotool
else
	install xorg-x11-server-Xvfb xauth xdotool
fi

# The window has to come up, and the app has to be running still.
export APP
xvfb-run -a sh -eu -c '
	"$APP" --data-dir /tmp/post73-check & app=$!
	n=0
	until xdotool search --onlyvisible --name Post73 > /dev/null 2>&1; do
		kill -0 $app || { echo "The app ended"; exit 1; }
		n=$((n + 1))
		[ $n -lt 30 ] || { echo "The app showed no window"; exit 1; }
		sleep 1
	done
	sleep 2
	kill -0 $app
	echo "Its window came up."
	kill $app'

case $FILE in
*.deb)
	apt-get purge -y -qq post73 > /dev/null
	[ ! -e "$DIR" ] || { echo "Files left in $DIR"; exit 1; }
	echo "Installs, runs and uninstalls." ;;
*) echo "Runs." ;;
esac
