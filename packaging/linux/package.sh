#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Makes the Linux tarball (docs/09 "Packaging") from a finished Release build:
#
#   bash packaging/linux/package.sh <build folder> <vcpkg triplet folder of projectM> <output folder> [version label]
#
# Unpack it in ~/.config/obs-studio/plugins/ . It needs the glibc and libstdc++ it was built with, or newer (printed below).
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/../stage-data.sh"
build=$1 projectm=$2
mkdir -p "$3"
out=$(cd "$3" && pwd)
name="MilkDOBS-$(package_version "${4:-}")-linux-x86_64"

stage="$out/stage"
rm -rf "$stage"
bin="$stage/milkdobs/bin/64bit"
mkdir -p "$bin"
cp "$build/obs/milkdobs.so" "$bin/"
cp -L "$projectm/lib/libprojectM-4.so" "$bin/" # the file, not the link: it is opened by this name
strip --strip-unneeded "$bin"/*.so
stage_data "$projectm" "$stage/milkdobs/data"

# T71 (static): only what OBS or the system brings. A library of ours in this list would not be found on a user's machine.
allowed='^(libobs|libobs-frontend-api|obs-frontend-api|libQt6(Core|Gui|Widgets)|libOpenGL|libEGL|libGL|libGLX|libGLdispatch|libstdc\+\+|libgcc_s|libc|libm|libdl|libpthread|ld-linux-x86-64)\.so(\.[0-9]+)*$'
bad=0
for file in "$bin"/*.so; do
  needs=$(readelf -dW "$file" | sed -nE 's/.*\(NEEDED\).*\[(.*)\]/\1/p')
  echo "${file##*/} needs:" $needs
  echo "  at least:" $(readelf -VW "$file" | grep -oE '(GLIBC|GLIBCXX|Qt)_[0-9.]+' | sort -Vu | awk -F_ '{last[$1] = $0} END {for (k in last) print last[k]}')
  if grep -vE "$allowed" <<<"$needs"; then bad=1; fi
  if readelf -dW "$file" | grep -E 'RPATH|RUNPATH' | grep -vF '[$ORIGIN]'; then bad=1; fi
done
if readelf -dW "$bin/milkdobs.so" | grep -i projectm; then bad=1; fi # loaded at run time, never linked
if [ $bad != 0 ]; then
  echo "T71 (static): FAIL, see the names above" >&2
  exit 1
fi
echo "T71 (static): PASS"

tar -C "$stage" --owner=0 --group=0 --numeric-owner --sort=name -czf "$out/$name.tar.gz" milkdobs
(cd "$out" && sha256sum "$name.tar.gz" >"$name.tar.gz.sha256")
tar -tzf "$out/$name.tar.gz"
echo "Built: $out/$name.tar.gz"
