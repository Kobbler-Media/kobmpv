#!/usr/bin/env bash
# Publishes the archive ios/build.sh made as a GitHub release, which is where kobapp's iOS build
# resolves it from.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=../versions.env
source "$ROOT/versions.env"
WORK="${KOBMPV_WORK:-$ROOT/work}"
ARCHIVE="$WORK/ios/$IOS_ARTIFACT-$VERSION.tar.gz"

[ -f "$ARCHIVE" ] || { echo "nothing built for $VERSION; run ios/build.sh first" >&2; exit 1; }

TAG="ios-v$VERSION"
[ -f "$ROOT/local.env" ] && source "$ROOT/local.env"
export GH_TOKEN="${GH_TOKEN:-$(gh auth token ${KOBMPV_GH_USER:+-u "$KOBMPV_GH_USER"})}"
gh release view "$TAG" -R Kobbler-Media/kobmpv >/dev/null 2>&1 ||
  gh release create "$TAG" -R Kobbler-Media/kobmpv --title "$TAG" --notes "$GROUP:$IOS_ARTIFACT:$VERSION"
gh release upload "$TAG" -R Kobbler-Media/kobmpv --clobber "$ARCHIVE"
echo "released $TAG"
