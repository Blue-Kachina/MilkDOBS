# SPDX-License-Identifier: GPL-3.0-or-later
# arm64 macOS, everything as shared libraries: projectM is LGPL-2.1 and has to stay a replaceable library (docs/09).
# vcpkg's own triplet of this name without the debug build, which nobody uses.

set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_CMAKE_SYSTEM_NAME Darwin)
set(VCPKG_OSX_ARCHITECTURES arm64)
set(VCPKG_OSX_DEPLOYMENT_TARGET 13.3) # the core needs std::to_chars for floating point
set(VCPKG_FIXUP_MACHO_RPATH ON) # each library finds the others in its own folder
set(VCPKG_BUILD_TYPE release)

# Workaround for ports with legacy CMakeLists that fail under CMake 4.x policy defaults.
set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DCMAKE_POLICY_VERSION_MINIMUM=3.5)
