# obs/: the OBS adapter (docs/02 "Layers": the only target that knows OBS).
#
# - milkdobs_obs_logic: the adapter's plain logic (no OBS, Qt, GL or projectM), built and tested everywhere.
# - milkdobs (the module, docs/05 "Module identity"): Windows only for now, and only when the OBS SDK is
#   given with MILKDOBS_OBS_SDK_DIR (the prefix that holds cmake/libobsConfig.cmake, e.g. the obs-plugintemplate
#   .deps folder from M0: hosts/template-stock/.deps). projectM is never linked (docs/09).
#
# Staging for a portable OBS (legacy layout, the one portable 33.x scans):
#   <obs>/obs-plugins/64bit/milkdobs.dll
#   <obs>/obs-plugins/64bit/milkdobs/projectM-4.dll      (a subfolder: OBS tries to load every DLL in 64bit/)
#   <obs>/data/obs-plugins/milkdobs/{effects,locale}
# The target `milkdobs_stage` copies exactly that into MILKDOBS_STAGE_DIR (never into an installed OBS).

add_library(milkdobs_obs_logic STATIC
  src/logic/AdapterLogic.h
  src/logic/AdapterLogic.cpp
  src/dock/LibraryDock.Store.h
  src/dock/LibraryDock.Store.cpp
)
target_include_directories(milkdobs_obs_logic PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(milkdobs_obs_logic PUBLIC milkdobs_core PRIVATE milkdobs_warnings)

if(BUILD_TESTING)
  include(${PROJECT_SOURCE_DIR}/cmake/FetchCatch2.cmake)
  add_executable(milkdobs_obs_tests tests/AdapterLogicTests.cpp tests/LibraryStoreTests.cpp)
  milkdobs_test_no_crash_dialogs(milkdobs_obs_tests)
  target_link_libraries(milkdobs_obs_tests PRIVATE milkdobs_obs_logic milkdobs_core milkdobs_warnings
                                                   milkdobs_sanitizers Catch2::Catch2WithMain)
  include(Catch)
  catch_discover_tests(milkdobs_obs_tests)
endif()

set(MILKDOBS_OBS_SDK_DIR "" CACHE PATH "OBS SDK prefix (contains cmake/libobsConfig.cmake); empty: no module")
set(MILKDOBS_PROJECTM_DLL "" CACHE FILEPATH "Patched projectM-4.dll to stage next to the module (never linked)")
set(MILKDOBS_STAGE_DIR "" CACHE PATH "A PORTABLE OBS folder to stage the module into (milkdobs_stage)")

if(NOT WIN32 OR NOT TARGET milkdobs_engine OR MILKDOBS_OBS_SDK_DIR STREQUAL "")
  message(STATUS "milkdobs OBS module: skipped (needs Windows, the engine and MILKDOBS_OBS_SDK_DIR)")
  return()
endif()

list(PREPEND CMAKE_PREFIX_PATH "${MILKDOBS_OBS_SDK_DIR}")
find_package(libobs REQUIRED CONFIG)
find_package(obs-frontend-api REQUIRED CONFIG)

add_library(milkdobs MODULE
  src/Module.cpp
  src/Runtime.h
  src/Runtime.cpp
  src/VisualizerSource.h
  src/VisualizerSource.cpp
  src/Compositor.h
  src/Compositor.cpp
  src/FrontendHotkeys.h
  src/FrontendHotkeys.cpp
  src/OscServer.h
  src/OscServer.cpp
  src/WebsocketVendor.h
  src/WebsocketVendor.cpp
  src/AudioTap.h
  src/AudioTap.cpp
  src/ObsSettings.h
  src/ObsSettings.cpp
  src/StatusImage.h
  src/StatusImage.cpp
  src/TestHook.h
  src/TestHook.cpp
)
target_compile_features(milkdobs PRIVATE cxx_std_20)
# obs-websocket's vendor API: one header, vendored (third_party/obs-websocket/PROVENANCE.md). Not our warnings.
target_include_directories(milkdobs SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/third_party/obs-websocket)

# The docks (docs/06) use Qt widgets: OBS's own Qt at run time, the obs-deps headers and import libraries here.
# Without them the module still builds; everything else works through hotkeys, OSC and the properties.
file(GLOB _qt LIST_DIRECTORIES true "${MILKDOBS_OBS_SDK_DIR}/obs-deps-qt6-*")
set(MILKDOBS_QT_DIR "${_qt}" CACHE PATH "obs-deps Qt 6 prefix (contains lib/cmake/Qt6); empty: no docks")
if(MILKDOBS_QT_DIR)
  list(PREPEND CMAKE_PREFIX_PATH "${MILKDOBS_QT_DIR}")
  find_package(Qt6 REQUIRED COMPONENTS Widgets)
  target_sources(milkdobs PRIVATE src/dock/ControllerDock.h src/dock/ControllerDock.cpp
                                  src/dock/SourceDisplay.h src/dock/SourceDisplay.cpp
                                  src/dock/LibraryDock.h src/dock/LibraryDock.cpp
                                  src/dock/LibraryDock.Widget.h src/dock/LibraryDock.Widget.cpp)
  target_link_libraries(milkdobs PRIVATE Qt6::Widgets)
  # The library list, timed with a full pack. Qt's "minimal" platform: no window reaches the desktop.
  if(BUILD_TESTING)
    add_executable(milkdobs_library_dock_tests tests/LibraryDockTests.cpp src/dock/LibraryDock.Widget.cpp)
    milkdobs_test_no_crash_dialogs(milkdobs_library_dock_tests)
    target_compile_definitions(milkdobs_library_dock_tests PRIVATE NOMINMAX)
    target_link_libraries(milkdobs_library_dock_tests PRIVATE milkdobs_obs_logic milkdobs_core milkdobs_warnings
                                                              milkdobs_sanitizers Catch2::Catch2 Qt6::Widgets)
    add_test(NAME library_dock_timing COMMAND milkdobs_library_dock_tests)
    get_target_property(_qt_core Qt6::Core LOCATION)
    cmake_path(GET _qt_core PARENT_PATH _qt_bin)
    set_tests_properties(library_dock_timing PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=minimal;QT_QPA_PLATFORM_PLUGIN_PATH=${_qt_bin}/../plugins/platforms"
      ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}"
      RUN_SERIAL TRUE TIMEOUT 300)
  endif()
else()
  message(STATUS "milkdobs docks: skipped (no MILKDOBS_QT_DIR)")
  target_sources(milkdobs PRIVATE src/dock/ControllerDock.h src/dock/NoDock.cpp
                                  src/dock/LibraryDock.h src/dock/LibraryDock.None.cpp)
endif()
target_compile_definitions(milkdobs PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(milkdobs PRIVATE milkdobs_obs_logic milkdobs_engine milkdobs_core OBS::libobs
                                       OBS::obs-frontend-api gdi32 user32 ws2_32 dxgi psapi milkdobs_warnings)
set_target_properties(milkdobs PROPERTIES PREFIX "" OUTPUT_NAME "milkdobs")

set(_stage "${MILKDOBS_STAGE_DIR}")
if(NOT _stage STREQUAL "" AND NOT EXISTS "${_stage}/portable_mode.txt")
  message(FATAL_ERROR "MILKDOBS_STAGE_DIR (${_stage}) is not a portable OBS (no portable_mode.txt). "
                      "Never stage into an installed OBS (CLAUDE.md).")
endif()
if(NOT _stage STREQUAL "")
  set(_copy_projectm "")
  if(NOT MILKDOBS_PROJECTM_DLL STREQUAL "")
    set(_copy_projectm COMMAND ${CMAKE_COMMAND} -E copy_if_different "${MILKDOBS_PROJECTM_DLL}"
                               "${_stage}/obs-plugins/64bit/milkdobs/projectM-4.dll")
  endif()
  add_custom_target(milkdobs_stage
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_stage}/obs-plugins/64bit/milkdobs"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:milkdobs>" "${_stage}/obs-plugins/64bit/"
    ${_copy_projectm}
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/data" "${_stage}/data/obs-plugins/milkdobs"
    DEPENDS milkdobs
    COMMENT "Staging milkdobs into the portable OBS at ${_stage}"
    VERBATIM)
endif()
