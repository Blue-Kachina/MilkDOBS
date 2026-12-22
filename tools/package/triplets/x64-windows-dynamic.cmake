# SPDX-License-Identifier: GPL-3.0-or-later
# Copied from MilkDAWp2 triplets/x64-windows-dynamic.cmake (same author), comment shortened.
# x64 Windows, everything as DLLs: projectM is LGPL-2.1 and has to stay a replaceable library (docs/09).

set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)

# Use the default Windows toolchain.
set(VCPKG_CMAKE_SYSTEM_NAME "")

# Workaround for ports with legacy CMakeLists that fail under CMake 4.x policy defaults.
set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DCMAKE_POLICY_VERSION_MINIMUM=3.5)
