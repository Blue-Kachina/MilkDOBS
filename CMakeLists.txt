cmake_minimum_required(VERSION 3.25)
project(MilkDOBS VERSION 0.1.0 LANGUAGES C CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(FATAL_ERROR "In-source builds are not supported; configure into a separate build directory.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON) # Linux: core and engine end up in the OBS module, a shared library

set(MILKDOBS_VERSION_LABEL "${PROJECT_VERSION}-dev" CACHE STRING "Version text shown to users")

include(CTest)
include(cmake/Warnings.cmake)
include(cmake/Sanitizers.cmake)

# The portable core: no OBS, Qt, GL or projectM.
add_subdirectory(core)

# The engine: GL + projectM loaded at run time. No OBS or Qt.
option(MILKDOBS_BUILD_ENGINE "Build the engine (needs OpenGL; off: the portable core only)" ON)
if(MILKDOBS_BUILD_ENGINE)
  add_subdirectory(engine)
  add_subdirectory(tools/mdo-bench) # Windows only for now, like mdo-probe
endif()

add_subdirectory(tools/mdo-probe)
add_subdirectory(tools/mdo-convert)

# The OBS adapter (M3). Off by default for now; obs/CMakeLists.txt explains MILKDOBS_OBS_SDK_DIR.
option(MILKDOBS_BUILD_OBS "Build the OBS adapter in obs/ (its logic tests, and the module when the SDK is given)" OFF)
if(MILKDOBS_BUILD_OBS)
  add_subdirectory(obs)
endif()

# Release packaging (M10). After obs/, whose module target it packages.
add_subdirectory(tools/package)
