# Release packaging (docs/09 "Packaging"): the `milkdobs_package` target and the script tests. Windows only.
find_program(MILKDOBS_PWSH NAMES pwsh)
if(NOT WIN32 OR NOT MILKDOBS_PWSH)
  return()
endif()

if(BUILD_TESTING)
  add_test(NAME package_scripts
    COMMAND ${MILKDOBS_PWSH} -NoProfile -File ${CMAKE_CURRENT_SOURCE_DIR}/Test-Package.ps1
            -Work ${CMAKE_CURRENT_BINARY_DIR}/test-work)
endif()

set(MILKDOBS_PROJECTM_DIR "" CACHE PATH "vcpkg triplet folder of the patched projectM (bin/, share/), for packaging")
if(TARGET milkdobs AND NOT MILKDOBS_PROJECTM_DIR STREQUAL "")
  add_custom_target(milkdobs_package
    COMMAND ${MILKDOBS_PWSH} -NoProfile -File ${CMAKE_CURRENT_SOURCE_DIR}/New-Package.ps1
            -BuildDir ${PROJECT_BINARY_DIR} -ProjectMDir ${MILKDOBS_PROJECTM_DIR}
    DEPENDS milkdobs
    USES_TERMINAL
    VERBATIM)
endif()
