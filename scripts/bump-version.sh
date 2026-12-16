#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Telly contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Sets a new version in CMake, the RPM specs and AppStream, then commits and tags it.
# Usage: scripts/bump-version.sh 0.2.0 "What changed, in one sentence"
# Push afterwards with: git push origin main --follow-tags

set -euo pipefail

VERSION=${1:?new version, for example 0.2.0}
NOTE=${2:?one sentence about this release}
[[ $VERSION =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "Use a semver version like 1.2.3"; exit 1; }

cd "$(dirname "$0")/.."
TODAY=$(date +%Y-%m-%d)
SPEC_DATE=$(LC_ALL=C date +"%a %b %d %Y")

sed -i "s/^project(telly VERSION [0-9.]*/project(telly VERSION $VERSION/" CMakeLists.txt
sed -i "s/^Version: .*/Version:        $VERSION/" packaging/rpm/telly.spec packaging/fedora/telly.spec packaging/opensuse/telly.spec
sed -i "s/^%changelog$/%changelog\n* $SPEC_DATE Telly contributors - $VERSION-1\n- $NOTE\n/" packaging/rpm/telly.spec
sed -i "s|  <releases>|  <releases>\n    <release version=\"$VERSION\" date=\"$TODAY\">\n      <description>\n        <p>$NOTE</p>\n      </description>\n    </release>|" src/io.github.onuralpszr.telly.metainfo.xml

git add CMakeLists.txt packaging/rpm/telly.spec packaging/fedora/telly.spec packaging/opensuse/telly.spec src/io.github.onuralpszr.telly.metainfo.xml
git commit -sm "chore(release): 🔖 release v$VERSION"
git tag -s "v$VERSION" -m "Telly $VERSION"
echo "Tagged v$VERSION. Push with: git push origin main --follow-tags"
