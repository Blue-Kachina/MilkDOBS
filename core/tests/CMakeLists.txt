include(${CMAKE_SOURCE_DIR}/cmake/FetchCatch2.cmake)

add_executable(milkdobs_core_tests
  VersionTests.cpp
  AudioRingTests.cpp
  AudioRingTimestampTests.cpp
  FrameMailboxTests.cpp
  BoundaryTests.cpp
  ControlBusTests.cpp
  SettingsSchemaTests.cpp
  MessagesTests.cpp
  FftTests.cpp
  ResampleTests.cpp
  AdaptiveQualityTests.cpp
  AnalyzerTests.cpp
  OnsetDetectorTests.cpp
  TempoTrackerTests.cpp
  BeatClockTests.cpp
  ParameterModelTests.cpp
  PlaylistTests.cpp
  PresetMetadataTests.cpp
  PresetLibraryTests.cpp
  SectionDetectorTests.cpp
  TransitionSchedulerTests.cpp
  StateSchemaTests.cpp
  WavTests.cpp
  ScoringTests.cpp
  SeqlockSnapshotTests.cpp
  VisualControlsTests.cpp
  OscAddressTests.cpp
  MilkdawpPresetTests.cpp
  MilkConvertTests.cpp
  PresetFileTests.cpp
  PresetInputsTests.cpp
  Sha256Tests.cpp
  TransitionCurvesTests.cpp
  HotkeyMapTests.cpp
  RackModelTests.cpp
  KeyboardMapTests.cpp
  LibraryModelTests.cpp
  MusicVariablesTests.cpp
  MacroDriftTests.cpp
  PresetCompileTimeCacheTests.cpp
  StripDirectorTests.cpp
  StripAnalysisTests.cpp
  TapClockTests.cpp
  OscInputTests.cpp
  ParseDoubleTests.cpp
  RemoteJsonTests.cpp
  OscFeedbackTests.cpp
  EventPumpTests.cpp
  SubjectMatteTests.cpp
  FixtureTests.cpp
)
milkdobs_test_no_crash_dialogs(milkdobs_core_tests)

target_link_libraries(milkdobs_core_tests PRIVATE
  milkdobs_core
  milkdobs_warnings
  milkdobs_sanitizers
  Catch2::Catch2WithMain
)

target_compile_definitions(milkdobs_core_tests PRIVATE MILKDOBS_FIXTURES_DIR="${CMAKE_SOURCE_DIR}/fixtures"
  MILKDOBS_COLLECTIONS_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/collections")

include(CTest)
include(Catch)
catch_discover_tests(milkdobs_core_tests)

