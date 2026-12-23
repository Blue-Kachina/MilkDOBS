#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Makes the macOS plugin bundle (docs/09 "Packaging") from a finished Release build:
#
#   bash packaging/macos/package.sh <build folder> <vcpkg triplet folder of projectM> <output folder> [version label]
#
# Unpack it in "~/Library/Application Support/obs-studio/plugins/". The bundle has only an ad-hoc signature, which arm64
# demands, and is not notarized: macOS quarantines a downloaded copy until the user runs
#   xattr -dr com.apple.quarantine milkdobs.plugin
# UNTESTED ON HARDWARE: this only shows that it builds and that its libraries resolve.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/../stage-data.sh"
build=$1 projectm=$2
mkdir -p "$3"
out=$(cd "$3" && pwd)
name="MilkDOBS-$(package_version "${4:-}")-macos-$(uname -m)-untested"

bundle="$out/stage/milkdobs.plugin"
rm -rf "$out/stage"
mkdir -p "$out/stage"
cp -R "$build/obs/milkdobs.plugin" "$out/stage/"
mkdir -p "$bundle/Contents/Frameworks" "$bundle/Contents/Resources"
cp -L "$projectm/lib/libprojectM-4.dylib" "$bundle/Contents/Frameworks/"
stage_data "$projectm" "$bundle/Contents/Resources"
plutil -lint "$bundle/Contents/Info.plist"

# T71 (static): only what OBS or the system brings.
allowed='^(@rpath/(libobs|QtCore|QtGui|QtWidgets)\.framework/|@rpath/obs-frontend-api(\.[0-9]+)?\.dylib|/usr/lib/|/System/Library/)'
bad=0
for file in "$bundle/Contents/MacOS/milkdobs" "$bundle/Contents/Frameworks/libprojectM-4.dylib"; do
  id=$(otool -D "$file" | tail -n +2)
  needs=$(otool -L "$file" | tail -n +2 | awk '{print $1}' | grep -vxF "${id:-none}" || true)
  echo "${file##*/} ($(lipo -archs "$file")) needs:"
  echo "$needs"
  if grep -vE "$allowed" <<<"$needs"; then bad=1; fi
  if otool -l "$file" | grep -A2 LC_RPATH | grep ' path ' | grep -v '@'; then bad=1; fi # a folder of the build machine
done
if [ $bad != 0 ]; then
  echo "T71 (static): FAIL, see the names above" >&2
  exit 1
fi
echo "T71 (static): PASS"

codesign --force --sign - "$bundle/Contents/Frameworks/libprojectM-4.dylib"
codesign --force --sign - "$bundle"
codesign --verify --deep --strict --verbose=2 "$bundle"

(cd "$out/stage" && ditto -c -k --keepParent milkdobs.plugin "$out/$name.zip") # a zip artifact would lose the exec bits
(cd "$out" && shasum -a 256 "$name.zip" >"$name.zip.sha256")
unzip -l "$out/$name.zip"
echo "Built: $out/$name.zip"
