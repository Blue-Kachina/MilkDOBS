if(WIN32)
  add_executable(mdo-probe main.cpp)
  target_link_libraries(mdo-probe PRIVATE opengl32 dxgi user32 gdi32 milkdobs_warnings)
endif()
