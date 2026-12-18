#!/usr/bin/env bash
# Publishes the tarball linux/build.sh made as the linux-v<VERSION> GitHub release, which kobapp's
# desktop build resolves from.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=../versions.env
source "$ROOT/versions.env"
WORK="${KOBMPV_WORK:-$ROOT/work}"
ARCHIVE="$WORK/linux/libmpv-linux-x64-$VERSION.tar.gz"

[ -f "$ARCHIVE" ] || { echo "nothing built for $VERSION; run linux/build.sh first" >&2; exit 1; }

TAG="linux-v$VERSION"
[ -f "$ROOT/local.env" ] && source "$ROOT/local.env"
export GH_TOKEN="${GH_TOKEN:-$(gh auth token ${KOBMPV_GH_USER:+-u "$KOBMPV_GH_USER"})}"
gh release view "$TAG" -R Kobbler-Media/kobmpv >/dev/null 2>&1 ||
  gh release create "$TAG" -R Kobbler-Media/kobmpv --title "$TAG" --notes "dev.kobbler.mpv:libmpv-linux-x64:$VERSION"
gh release upload "$TAG" -R Kobbler-Media/kobmpv --clobber "$ARCHIVE"
echo "released $TAG"
