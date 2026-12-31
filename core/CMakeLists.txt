add_library(milkdobs_core STATIC
  include/milkdobs/core/Version.h
  src/Version.cpp
  include/milkdobs/core/AudioRing.h
  src/AudioRing.cpp
  include/milkdobs/core/FrameMailbox.h
  include/milkdobs/core/Boundary.h
  src/Boundary.cpp
  include/milkdobs/core/ControlBus.h
  src/ControlBus.cpp
  include/milkdobs/core/SettingsSchema.h
  src/SettingsSchema.cpp
  include/milkdobs/core/Messages.h
  include/milkdobs/core/Fft.h
  src/Fft.cpp
  include/milkdobs/core/Resample.h
  src/Resample.cpp
  include/milkdobs/core/AdaptiveQuality.h
  src/AdaptiveQuality.cpp
  include/milkdobs/core/Analyzer.h
  src/Analyzer.cpp
  include/milkdobs/core/OnsetDetector.h
  src/OnsetDetector.cpp
  include/milkdobs/core/TempoTracker.h
  src/TempoTracker.cpp
  include/milkdobs/core/BeatClock.h
  src/BeatClock.cpp
include/milkdobs/core/ParameterModel.h
  src/ParameterModel.cpp
  include/milkdobs/core/Playlist.h
  src/Playlist.cpp
  include/milkdobs/core/PresetLibrary.h
  include/milkdobs/core/PresetMetadata.h
  src/PresetMetadata.cpp
  src/PresetLibrary.cpp
  include/milkdobs/core/SectionDetector.h
  src/SectionDetector.cpp
  include/milkdobs/core/TransitionScheduler.h
  src/TransitionScheduler.cpp
  include/milkdobs/core/StateSchema.h
  src/StateSchema.cpp
include/milkdobs/core/Wav.h
  src/Wav.cpp
  include/milkdobs/core/Scoring.h
  src/Scoring.cpp
  include/milkdobs/core/SeqlockSnapshot.h
  include/milkdobs/core/Diagnostics.h
  include/milkdobs/core/VisualControls.h
  src/VisualControls.cpp
  include/milkdobs/core/MacroLock.h
  src/MacroLock.cpp
  include/milkdobs/core/MilkdawpPreset.h
  src/MilkdawpPreset.cpp
  include/milkdobs/core/PresetFile.h
  src/PresetFile.cpp
  include/milkdobs/core/MilkConvert.h
  src/MilkConvert.cpp
  include/milkdobs/core/Sha256.h
  src/Sha256.cpp
include/milkdobs/core/PresetClock.h
  src/PresetClock.cpp
  include/milkdobs/core/OscAddress.h
  src/OscAddress.cpp
  include/milkdobs/core/PresetInputs.h
  src/PresetInputs.cpp
  include/milkdobs/core/PresetCompileTimeCache.h
  include/milkdobs/core/TransitionCurves.h
  src/TransitionCurves.cpp
  include/milkdobs/core/HotkeyMap.h
  src/HotkeyMap.cpp
  include/milkdobs/core/RackModel.h
  src/RackModel.cpp
  include/milkdobs/core/KeyboardMap.h
  src/KeyboardMap.cpp
  include/milkdobs/core/LibraryModel.h
  src/LibraryModel.cpp
  include/milkdobs/core/MusicVariables.h
  src/MusicVariables.cpp
  include/milkdobs/core/MacroDrift.h
  src/MacroDrift.cpp
  include/milkdobs/core/StripDirector.h
  src/StripDirector.cpp
  include/milkdobs/core/StripAnalysis.h
  src/StripAnalysis.cpp
  include/milkdobs/core/TapClock.h
  src/TapClock.cpp
  include/milkdobs/core/OscInput.h
  src/OscInput.cpp
  src/ParseDouble.h
  include/milkdobs/core/RemoteJson.h
  src/RemoteJson.cpp
  include/milkdobs/core/OscFeedback.h
  src/OscFeedback.cpp
  include/milkdobs/core/SubjectMatte.h
  src/SubjectMatte.cpp
  include/milkdobs/core/EventPump.h
)

target_include_directories(milkdobs_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_compile_features(milkdobs_core PUBLIC cxx_std_20)
target_link_libraries(milkdobs_core PRIVATE milkdobs_warnings)
target_link_libraries(milkdobs_core PUBLIC milkdobs_sanitizers)

# Only Version.cpp sees these, so changing the label recompiles one file.
set_source_files_properties(src/Version.cpp PROPERTIES COMPILE_DEFINITIONS
  "MILKDOBS_VERSION_MAJOR=${PROJECT_VERSION_MAJOR};MILKDOBS_VERSION_MINOR=${PROJECT_VERSION_MINOR};MILKDOBS_VERSION_PATCH=${PROJECT_VERSION_PATCH};MILKDOBS_VERSION_LABEL=\"${MILKDOBS_VERSION_LABEL}\"")

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

