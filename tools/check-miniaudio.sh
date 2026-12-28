#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
#
# check-miniaudio.sh -- is there a newer miniaudio than the one in third_party/?
#
# Usage:
#   tools/check-miniaudio.sh                say which version we have and which is newest
#   tools/check-miniaudio.sh --open-issue   also open a GitHub issue if ours is older
#
# .github/workflows/miniaudio-check.yml runs the second form once a month. It
# needs gh, with GH_TOKEN and GH_REPO set. A version that already has an issue,
# open or closed, doesn't get another.

set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
UPSTREAM=https://github.com/mackron/miniaudio

ours="$(sed -n 's/^| Version | \*\*v\([0-9.]*\)\*\*.*/\1/p' "$HERE/third_party/README.md")"
newest="$(git ls-remote --tags --refs "$UPSTREAM" | sed 's#.*refs/tags/v\{0,1\}##' \
	| grep -E '^[0-9]+(\.[0-9]+)+$' | sort -V | tail -n 1)"
[[ -n "$ours" ]] || { echo "Couldn't find our version in third_party/README.md." >&2; exit 1; }
[[ -n "$newest" ]] || { echo "Couldn't find any releases at $UPSTREAM." >&2; exit 1; }

echo "ours: $ours, newest: $newest"
if [[ "$(printf '%s\n' "$ours" "$newest" | sort -V | tail -n 1)" = "$ours" ]]; then
	echo "miniaudio is up to date."
	exit 0
fi
echo "miniaudio $newest is out."
[[ "${1:-}" = --open-issue ]] || exit 0

title="Update miniaudio to $newest"
seen="$(gh api -X GET "repos/$GH_REPO/issues" -f state=all -f creator='github-actions[bot]' \
	-F per_page=100 --jq '.[].title')"
if grep -qxF "$title" <<<"$seen"; then
	echo "It already has an issue."
	exit 0
fi
gh api "repos/$GH_REPO/issues" --jq .html_url -f title="$title" -f body="miniaudio $newest is out, and Post73 has $ours. Post73 uses miniaudio for sound cards.

- [What changed]($UPSTREAM/blob/$newest/CHANGES.md)
- The steps to update it are in \`third_party/README.md\`.

Try a real sound card before you merge the update. If you'd rather skip this version, close this issue, and you won't get another one until the next release."
