# SPDX-License-Identifier: GPL-3.0-or-later
# x64 Linux, everything as shared libraries: projectM is LGPL-2.1 and has to stay a replaceable library (docs/09).
# vcpkg's own triplet of this name without the debug build, which nobody uses.

set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_CMAKE_SYSTEM_NAME Linux)
set(VCPKG_FIXUP_ELF_RPATH ON) # each library finds the others in its own folder
set(VCPKG_BUILD_TYPE release)

# Workaround for ports with legacy CMakeLists that fail under CMake 4.x policy defaults.
set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DCMAKE_POLICY_VERSION_MINIMUM=3.5)
