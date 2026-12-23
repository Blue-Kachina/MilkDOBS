#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The OBS SDK for Linux and macOS, as tools/package/Get-ObsSdk.ps1 makes it for Windows: libobs and obs-frontend-api of the
# oldest OBS that MilkDOBS supports, built from the pinned sources. macOS also gets the pinned obs-deps and Qt 6; Linux uses
# the system's libraries (the packages are listed in .github/workflows/ci.yml).
#
#   bash packaging/get-obs-sdk.sh <new folder>      then configure with -DMILKDOBS_OBS_SDK_DIR=<that folder>
#
# The versions and the SHA-256 sums of the macOS files are those of obs-plugintemplate's buildspec.json.
set -euo pipefail

obs=31.1.1
obs_sha=39751f067bacc13d44b116c5138491b5f1391f91516d3d590d874edd21292291
deps=2025-07-11
deps_sha=495687e63383d1a287684b6e2e9bfe246bb8f156fe265926afb1a325af1edd2a
qt_sha=d3f5f04b6ea486e032530bdf0187cbda9a54e0a49621a4c8ba984c5023998867
github=https://github.com/obsproject

mkdir -p "$1"
sdk=$(cd "$1" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

fetch() { # url sha256 folder
  local file="$work/${1##*/}"
  curl -fsSL --retry 3 -o "$file" "$1"
  local sum
  if command -v sha256sum >/dev/null; then sum=$(sha256sum "$file"); else sum=$(shasum -a 256 "$file"); fi
  if [ "${sum%% *}" != "$2" ]; then
    echo "$1: SHA-256 is ${sum%% *}, expected $2" >&2
    exit 1
  fi
  mkdir -p "$3"
  tar -xf "$file" -C "$3"
  rm "$file"
}

fetch "$github/obs-studio/archive/refs/tags/$obs.tar.gz" "$obs_sha" "$work"
options=(-DOBS_CMAKE_VERSION:STRING=3.0.0 "-DOBS_VERSION_OVERRIDE:STRING=$obs"
  -DENABLE_PLUGINS=OFF -DENABLE_FRONTEND=OFF -DENABLE_UI=OFF -DENABLE_SCRIPTING=OFF)
if [ "$(uname)" = Darwin ]; then
  fetch "$github/obs-deps/releases/download/$deps/macos-deps-$deps-universal.tar.xz" "$deps_sha" "$work/deps"
  fetch "$github/obs-deps/releases/download/$deps/macos-deps-qt6-$deps-universal.tar.xz" "$qt_sha" "$sdk/obs-deps-qt6-$deps"
  options+=(-G Xcode -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
    "-DCMAKE_PREFIX_PATH=$work/deps;$sdk/obs-deps-qt6-$deps")
else
  options+=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib "-DCMAKE_INSTALL_PREFIX=$sdk")
fi

run() { # OBS's build says a lot; show it only when it fails
  if ! "$@" >"$work/log" 2>&1; then
    tail -n 100 "$work/log"
    exit 1
  fi
}
run cmake -S "$work/obs-studio-$obs" -B "$work/build" "${options[@]}"
run cmake --build "$work/build" --config Release --target obs-frontend-api --parallel
run cmake --install "$work/build" --config Release --component Development --prefix "$sdk"
echo "OBS SDK $obs is in $sdk"
