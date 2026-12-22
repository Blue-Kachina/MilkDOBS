# The engine: GL contexts, decks and projectM, loaded at run time. No OBS, no Qt.
if(NOT WIN32)
  message(STATUS "milkdobs_engine: Windows (WGL) only for now; Linux and macOS are M8 and M9")
  return()
endif()

add_library(milkdobs_engine STATIC
  include/milkdobs/engine/GlApi.h
  src/GlApi.cpp
  include/milkdobs/engine/GlContext.h
  src/GlContext.cpp
  include/milkdobs/engine/ProjectM.h
  src/ProjectM.cpp
  include/milkdobs/engine/FramePublisher.h
  src/FramePublisher.cpp
  include/milkdobs/engine/InteropPublisher.h
  src/InteropPublisher.cpp
  include/milkdobs/engine/Deck.h
  src/Deck.cpp
)
target_include_directories(milkdobs_engine PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(milkdobs_engine PUBLIC cxx_std_20)
# projectM is deliberately NOT linked: it is loaded with LoadLibrary at run time (docs/09).
target_link_libraries(milkdobs_engine PUBLIC milkdobs_core opengl32 user32 gdi32 d3d11 dxgi)
target_link_libraries(milkdobs_engine PRIVATE milkdobs_warnings)

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
