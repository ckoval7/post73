#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
#
# Build the Linux downloads, a .deb and an AppImage, for the kind of processor this
# runs on:
#
#   tools/build-linux-packages.sh dist [0.5.0-rc.1]
#
# Needs Docker, and Go for Pat. The rest happens in Debian 12, the oldest system the
# packages support: they run on that and on anything newer, and Raspberry Pi OS is
# Debian. Builds what is committed. The second argument names a test version.

set -euo pipefail

SYSTEM=${SYSTEM:-debian:12}
PAT_VERSION=v1.1.0

if [[ "${1:-}" != --inside ]]; then
	OUT=$(realpath -m "${1:?usage: build-linux-packages.sh OUTDIR [VERSION-NAME]}")
	ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
	mkdir -p "$OUT"
	CGO_ENABLED=0 go install -trimpath -ldflags "-s -w" "github.com/la5nta/pat@$PAT_VERSION"
	GOROOT=$(go env GOROOT)
	CACHE=$(go env GOMODCACHE)
	exec docker run --rm -v "$ROOT:/source:ro" -v "$OUT:/out" -v "$GOROOT:/go:ro" -v "$CACHE:/gomod:ro" \
		-v "$(go env GOPATH)/bin/pat:/pat:ro" -e GOMODCACHE=/gomod -e GOTOOLCHAIN=local \
		-e PAT=/pat -e "PAT_SOURCE=/gomod/github.com/la5nta/pat@$PAT_VERSION" \
		-e "NAME=${2:-}" -e "OWNER=$(id -u):$(id -g)" \
		"$SYSTEM" /source/tools/build-linux-packages.sh --inside
fi

export DEBIAN_FRONTEND=noninteractive PATH="$PATH:/go/bin"
apt-get update -qq
apt-get install -y -qq --no-install-recommends build-essential git ca-certificates curl file python3 \
	cmake ninja-build qt6-base-dev libqt6svg6-dev > /tmp/apt.log 2>&1 || { cat /tmp/apt.log; exit 1; }
git config --global --add safe.directory '*'
git clone -q /source /build
cd /build
make -j"$(nproc)" ardopb
cmake -S desktop -B desktop/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build desktop/build

[[ -n "$NAME" ]] || unset NAME
[[ -z "${NAME:-}" ]] || export DEB_VERSION=${NAME/-/\~}   # 0.5.0~rc.1 comes before 0.5.0.
tools/package-desktop-deb.sh /out
tools/package-appimage.sh /out
if [[ "${DEB_VERSION:-}" != "${NAME:-}" ]]; then   # GitHub changes a ~ in a file name.
	mv "/out/post73_${DEB_VERSION}_$(dpkg --print-architecture).deb" \
		"/out/post73_${NAME}_$(dpkg --print-architecture).deb"
fi
chown "$OWNER" /out/*
