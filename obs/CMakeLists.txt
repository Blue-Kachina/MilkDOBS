# obs/: the OBS adapter (docs/02 "Layers": the only target that knows OBS).
#
# - milkdobs_obs_logic: the adapter's plain logic (no OBS, Qt, GL or projectM), built and tested everywhere.
# - milkdobs (the module, docs/05 "Module identity"): only when the OBS SDK is given with MILKDOBS_OBS_SDK_DIR: the prefix
#   where OBS's "Development" component is installed (Windows: the obs-plugintemplate .deps folder from M0,
#   hosts/template-stock/.deps; Linux and macOS: what packaging/get-obs-sdk.sh makes). projectM is never linked (docs/09).
#   Linux takes the system's Qt 6, macOS the one from obs-deps, and both need it: Qt also draws the status card there.
#
# Staging for a portable OBS on Windows (33 or newer), as the package has it:
#   <obs>/plugins/milkdobs/{milkdobs.dll,projectM-4.dll,data/{effects,locale}}
# The target `milkdobs_stage` copies exactly that into MILKDOBS_STAGE_DIR (never into an installed OBS).

add_library(milkdobs_obs_logic STATIC
  src/logic/AdapterLogic.h
  src/logic/AdapterLogic.cpp
  src/logic/AtomicPointer.h
  src/logic/DisplayLogic.h
  src/logic/FollowDriver.h
  src/logic/FollowDriver.cpp
  src/dock/LibraryDock.Store.h
  src/dock/LibraryDock.Store.cpp
)
target_include_directories(milkdobs_obs_logic PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(milkdobs_obs_logic PUBLIC milkdobs_core PRIVATE milkdobs_warnings)

if(BUILD_TESTING)
  include(${PROJECT_SOURCE_DIR}/cmake/FetchCatch2.cmake)
  add_executable(milkdobs_obs_tests tests/AdapterLogicTests.cpp tests/DisplayLogicTests.cpp tests/FollowDriverTests.cpp
                                    tests/LibraryStoreTests.cpp tests/AtomicPointerTests.cpp)
  milkdobs_test_no_crash_dialogs(milkdobs_obs_tests)
  target_link_libraries(milkdobs_obs_tests PRIVATE milkdobs_obs_logic milkdobs_core milkdobs_warnings
                                                   milkdobs_sanitizers Catch2::Catch2WithMain)
  include(Catch)
  catch_discover_tests(milkdobs_obs_tests)
endif()

set(MILKDOBS_OBS_SDK_DIR "" CACHE PATH "OBS SDK prefix (where libobsConfig.cmake is installed); empty: no module")
set(MILKDOBS_PROJECTM_DLL "" CACHE FILEPATH "Patched projectM-4.dll to stage next to the module (never linked)")
set(MILKDOBS_STAGE_DIR "" CACHE PATH "A PORTABLE OBS folder to stage the module into (milkdobs_stage)")

if(NOT TARGET milkdobs_engine OR MILKDOBS_OBS_SDK_DIR STREQUAL "")
  message(STATUS "milkdobs OBS module: skipped (needs the engine and MILKDOBS_OBS_SDK_DIR)")
  return()
endif()

list(PREPEND CMAKE_PREFIX_PATH "${MILKDOBS_OBS_SDK_DIR}")
if(APPLE)
  list(PREPEND CMAKE_FRAMEWORK_PATH "${MILKDOBS_OBS_SDK_DIR}/Frameworks") # libobs is a framework there
endif()
find_package(libobs REQUIRED CONFIG)
find_package(obs-frontend-api REQUIRED CONFIG)

if(WIN32)
  set(_os_sources src/OsSupport.Windows.cpp src/StatusImage.cpp)
else()
  set(_os_sources src/OsSupport.Posix.cpp src/StatusImage.Qt.cpp)
endif()

add_library(milkdobs MODULE
  ${_os_sources}
  src/Module.cpp
  src/Runtime.h
  src/Runtime.cpp
  src/VisualizerSource.h
  src/VisualizerSource.cpp
  src/TextureInput.h
  src/TextureInput.cpp
  src/CuePreviewSource.h
  src/CuePreviewSource.cpp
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
  src/OsSupport.h
  src/StatusImage.h
  src/TestHook.h
  src/TestHook.cpp
)
target_compile_features(milkdobs PRIVATE cxx_std_20)
# obs-websocket's vendor API: one header, vendored (third_party/obs-websocket/PROVENANCE.md). Not our warnings.
target_include_directories(milkdobs SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/third_party/obs-websocket)

# The docks (docs/06) use Qt widgets: OBS's own Qt at run time, the obs-deps headers and import libraries here.
# Without them the module still builds; everything else works through hotkeys, OSC and the properties.
file(GLOB _qt LIST_DIRECTORIES true "${MILKDOBS_OBS_SDK_DIR}/obs-deps-qt6-*")
set(MILKDOBS_QT_DIR "${_qt}" CACHE PATH "obs-deps Qt 6 prefix (contains lib/cmake/Qt6); empty: no docks on Windows, the system's Qt elsewhere")
if(MILKDOBS_QT_DIR OR NOT WIN32)
  if(MILKDOBS_QT_DIR)
    list(PREPEND CMAKE_PREFIX_PATH "${MILKDOBS_QT_DIR}")
  endif()
  find_package(Qt6 REQUIRED COMPONENTS Widgets)
  if(NOT WIN32 AND NOT APPLE AND NOT TARGET Qt6::GuiPrivate) # Qt 6.10 made it a package of its own
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
  endif()
  # The dock's pictures are compiled in. On their own: rcc's code is not held to our warnings.
  add_library(milkdobs_dock_images STATIC src/dock/images/images.qrc)
  set_target_properties(milkdobs_dock_images PROPERTIES AUTORCC ON LINKER_LANGUAGE CXX POSITION_INDEPENDENT_CODE ON)
  target_link_libraries(milkdobs_dock_images PRIVATE Qt6::Core)
  # The docks' widgets know nothing of OBS (DockHost.h; the library's Hooks), so they are a library that their tests link too.
  add_library(milkdobs_dock_widgets STATIC
    src/dock/DockHost.h
    src/dock/DockWidgets.h
    src/dock/DockWidgets.cpp
    src/dock/LibraryDock.Folders.h
    src/dock/LibraryDock.Folders.cpp
    src/dock/LibraryDock.List.h
    src/dock/LibraryDock.List.cpp
    src/dock/LibraryDock.Widget.h
    src/dock/LibraryDock.Widget.cpp
    src/dock/PresetFacts.h
    src/dock/PresetInfoPopover.h
    src/dock/PresetInfoPopover.cpp
    src/dock/RackRowWidget.h
    src/dock/RackRowWidget.cpp
    src/dock/RackWidget.h
    src/dock/RackWidget.cpp
  )
  target_include_directories(milkdobs_dock_widgets PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(milkdobs_dock_widgets PUBLIC milkdobs_obs_logic milkdobs_core Qt6::Widgets PRIVATE milkdobs_dock_images milkdobs_warnings)
  set_target_properties(milkdobs_dock_widgets PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_sources(milkdobs PRIVATE src/dock/ControllerDock.h src/dock/ControllerDock.cpp
                                  src/dock/DockPlacement.h src/dock/DockPlacement.cpp
                                  src/dock/SourceDisplay.h src/dock/SourceDisplay.cpp
                                  src/dock/LibraryDock.h src/dock/LibraryDock.cpp)
  target_link_libraries(milkdobs PRIVATE milkdobs_dock_widgets Qt6::Widgets)
  if(NOT WIN32 AND NOT APPLE)
    target_link_libraries(milkdobs PRIVATE Qt6::GuiPrivate) # the wl_surface of a widget, as OBS itself gets it
  endif()

  if(BUILD_TESTING)
    add_executable(milkdobs_dock_tests tests/dock/RackWidgetTests.cpp tests/dock/LibraryWidgetTests.cpp)
    if(NOT WIN32)
      target_sources(milkdobs_dock_tests PRIVATE tests/StatusImageTests.cpp src/StatusImage.Qt.cpp)
    endif()
    milkdobs_test_no_crash_dialogs(milkdobs_dock_tests)
    target_link_libraries(milkdobs_dock_tests PRIVATE milkdobs_dock_widgets milkdobs_core milkdobs_warnings
                                                      Catch2::Catch2)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/dock-shots")
    target_compile_definitions(milkdobs_dock_tests PRIVATE
      "MILKDOBS_LOCALE_FILE=\"${CMAKE_CURRENT_SOURCE_DIR}/data/locale/en-US.ini\""
      "MILKDOBS_SHOT_DIR=\"${CMAKE_CURRENT_BINARY_DIR}/dock-shots\""
      "MILKDOBS_HOST_SCRIPTS=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/host\"")
    # No window appears (WA_DontShowOnScreen) and no input is made. One ctest entry: discovering cases would need
    # Qt's DLLs at build time.
    add_test(NAME dock_widgets COMMAND milkdobs_dock_tests)
    if(WIN32)
      set_tests_properties(dock_widgets PROPERTIES
        ENVIRONMENT_MODIFICATION
          "PATH=path_list_prepend:${MILKDOBS_QT_DIR}/bin;QT_QPA_PLATFORM_PLUGIN_PATH=set:${MILKDOBS_QT_DIR}/plugins/platforms")
    else() # a runner has no display
      set_tests_properties(dock_widgets PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()

  # The library list, timed with a full pack. Qt's "minimal" platform: no window reaches the desktop.
    add_executable(milkdobs_library_dock_tests tests/LibraryDockTests.cpp)
    milkdobs_test_no_crash_dialogs(milkdobs_library_dock_tests)
    target_compile_definitions(milkdobs_library_dock_tests PRIVATE NOMINMAX)
    target_link_libraries(milkdobs_library_dock_tests PRIVATE milkdobs_dock_widgets milkdobs_core milkdobs_warnings
                                                              milkdobs_sanitizers Catch2::Catch2 Qt6::Widgets)
    add_test(NAME library_dock_timing COMMAND milkdobs_library_dock_tests)
    if(WIN32)
      get_target_property(_qt_core Qt6::Core LOCATION)
      cmake_path(GET _qt_core PARENT_PATH _qt_bin)
      set_tests_properties(library_dock_timing PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=minimal;QT_QPA_PLATFORM_PLUGIN_PATH=${_qt_bin}/../plugins/platforms"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}"
        RUN_SERIAL TRUE TIMEOUT 300)
    else()
      set_tests_properties(library_dock_timing PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
                                                          RUN_SERIAL TRUE TIMEOUT 300)
    endif()
  endif()
else()
  message(STATUS "milkdobs docks: skipped (no MILKDOBS_QT_DIR)")
  target_sources(milkdobs PRIVATE src/dock/ControllerDock.h src/dock/NoDock.cpp
                                  src/dock/LibraryDock.h src/dock/LibraryDock.None.cpp)
endif()
target_link_libraries(milkdobs PRIVATE milkdobs_obs_logic milkdobs_engine milkdobs_core OBS::libobs
                                       OBS::obs-frontend-api milkdobs_warnings)
set_target_properties(milkdobs PROPERTIES PREFIX "" OUTPUT_NAME "milkdobs")
if(WIN32)
  target_compile_definitions(milkdobs PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_link_libraries(milkdobs PRIVATE gdi32 user32 ws2_32 dxgi psapi)
elseif(APPLE) # milkdobs.plugin; packaging/macos/package.sh adds projectM, the data and the licences
  set_target_properties(milkdobs PROPERTIES BUNDLE TRUE BUNDLE_EXTENSION plugin
    MACOSX_BUNDLE_INFO_PLIST "${PROJECT_SOURCE_DIR}/packaging/macos/Info.plist.in"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
else() # OBS loads modules with RTLD_NOW: a missing symbol must fail here, not there
  target_link_options(milkdobs PRIVATE -Wl,--no-undefined)
endif()
if(NOT WIN32) # no folder of the build machine in it: OBS has already loaded libobs and Qt
  set_target_properties(milkdobs PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
                                            BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "")
endif()
if(NOT WIN32)
  return() # the rest stages into a portable Windows OBS
endif()

set(_stage "${MILKDOBS_STAGE_DIR}")
if(NOT _stage STREQUAL "" AND NOT EXISTS "${_stage}/portable_mode.txt")
  message(FATAL_ERROR "MILKDOBS_STAGE_DIR (${_stage}) is not a portable OBS (no portable_mode.txt). "
                      "Never stage into an installed OBS (CLAUDE.md).")
endif()
if(NOT _stage STREQUAL "")
  set(_copy_projectm "")
  if(NOT MILKDOBS_PROJECTM_DLL STREQUAL "")
    set(_copy_projectm COMMAND ${CMAKE_COMMAND} -E copy_if_different "${MILKDOBS_PROJECTM_DLL}"
                               "${_stage}/plugins/milkdobs/projectM-4.dll")
  endif()
  # As the package has it (OBS 33 or newer). A copy staged in the old place would be loaded instead.
  add_custom_target(milkdobs_stage
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${_stage}/obs-plugins/64bit/milkdobs" "${_stage}/obs-plugins/64bit/milkdobs.dll"
                                       "${_stage}/data/obs-plugins/milkdobs"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_stage}/plugins/milkdobs"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:milkdobs>" "${_stage}/plugins/milkdobs/"
    ${_copy_projectm}
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/data" "${_stage}/plugins/milkdobs/data"
    DEPENDS milkdobs
    COMMENT "Staging milkdobs into the portable OBS at ${_stage}"
    VERBATIM)
endif()
