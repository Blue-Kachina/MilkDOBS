# The engine: GL contexts, decks and projectM, loaded at run time. No OBS, no Qt.
# Each OS has its own GlContext.*.cpp and Platform.*.cpp behind the same headers.
if(WIN32)
  set(platform_sources src/GlContext.Wgl.cpp src/Platform.Windows.cpp src/InteropPublisher.cpp)
  set(platform_libraries opengl32 user32 gdi32 d3d11 dxgi)
elseif(APPLE)
  find_package(OpenGL REQUIRED)
  set(platform_sources src/GlContext.Cgl.cpp src/Platform.Posix.cpp src/InteropPublisher.None.cpp)
  set(platform_libraries OpenGL::GL ${CMAKE_DL_LIBS})
else()
  find_package(OpenGL REQUIRED COMPONENTS OpenGL EGL) # Ubuntu: libgl-dev libopengl-dev libegl-dev
  find_package(Threads REQUIRED)
  set(platform_sources src/GlContext.Egl.cpp src/Platform.Posix.cpp src/InteropPublisher.None.cpp)
  set(platform_libraries OpenGL::OpenGL OpenGL::EGL Threads::Threads ${CMAKE_DL_LIBS})
endif()

add_library(milkdobs_engine STATIC
  include/milkdobs/engine/GlApi.h
  src/GlApi.cpp
  include/milkdobs/engine/GlContext.h
  src/NativeGlContext.h
  src/GlContext.cpp
  include/milkdobs/engine/ProjectM.h
  src/ProjectM.cpp
  include/milkdobs/engine/FramePublisher.h
  src/FramePublisher.cpp
  include/milkdobs/engine/InteropPublisher.h
  include/milkdobs/engine/Deck.h
  src/Deck.cpp
  src/Platform.h
  ${platform_sources}
)
target_include_directories(milkdobs_engine PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(milkdobs_engine PUBLIC cxx_std_20)
# projectM is deliberately NOT linked: it is loaded by name at run time (docs/09).
target_link_libraries(milkdobs_engine PUBLIC milkdobs_core ${platform_libraries})
target_link_libraries(milkdobs_engine PRIVATE milkdobs_warnings)
if(APPLE)
  target_compile_definitions(milkdobs_engine PUBLIC GL_SILENCE_DEPRECATION) # all of OpenGL is deprecated there
endif()

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
