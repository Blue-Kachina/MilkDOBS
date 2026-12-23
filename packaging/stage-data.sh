#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Sourced by linux/package.sh and macos/package.sh.

tree=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)

# The data folder: effects, locale, and the licences and notices that tools/package/New-Package.ps1 also ships.
stage_data() { # <vcpkg triplet folder of projectM> <data folder>
  local licenses="$2/licenses" port
  mkdir -p "$licenses/projectm-source"
  cp -R "$tree/obs/data/effects" "$tree/obs/data/locale" "$2/"
  cp "$tree/LICENSES/GPL-3.0-or-later.txt" "$tree/THIRD_PARTY_NOTICES.md" "$licenses/"
  for port in projectm projectm-eval glm; do
    cp "$1/share/$port/copyright" "$licenses/$port-copyright.txt"
  done
  cp "$tree"/vcpkg-overlays/projectm/{portfile.cmake,vcpkg.json,0001-set-preset-variable.patch,PROVENANCE.md} \
    "$licenses/projectm-source/"
}

# project(VERSION) with -dev, or the label given.
package_version() { # [label]
  if [ -n "${1:-}" ]; then
    echo "$1"
  else
    echo "$(sed -nE 's/^project\(MilkDOBS VERSION ([0-9.]+).*/\1/p' "$tree/CMakeLists.txt")-dev"
  fi
}
