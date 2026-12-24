include(${CMAKE_SOURCE_DIR}/cmake/FetchCatch2.cmake)

# Engine tests need a GL 3.3 context. Where none exists (a headless CI runner), the GL cases report
# SKIPPED with the reason instead of passing silently. DeckTests also skips without MILKDOBS_TEST_PROJECTM_DLL (an
# environment variable: the path of the patched projectM library).
add_executable(milkdobs_engine_tests
  FramePublisherTests.cpp
  DeckTests.cpp
  GlContextTests.cpp
  TestEnv.h
)
if(WIN32)
  target_sources(milkdobs_engine_tests PRIVATE InteropPublisherTests.cpp)
else()
  target_sources(milkdobs_engine_tests PRIVATE InteropUnavailableTests.cpp)
endif()
milkdobs_test_no_crash_dialogs(milkdobs_engine_tests)

target_link_libraries(milkdobs_engine_tests PRIVATE
  milkdobs_engine
  milkdobs_warnings
  Catch2::Catch2WithMain
)

target_compile_definitions(milkdobs_engine_tests PRIVATE
  MILKDOBS_ORIGINALS_DIR="${CMAKE_SOURCE_DIR}/presets/MilkDOBS Originals")

include(Catch)
# The labels (engine, gpu) come from the test tags. PROPERTIES LABELS "engine;gpu" would split at the semicolon and take
# Catch2's SKIP_RETURN_CODE with it, so that ctest called a skipped test failed.
catch_discover_tests(milkdobs_engine_tests ADD_TAGS_AS_LABELS)
