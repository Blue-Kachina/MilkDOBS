if(WIN32)
  add_executable(mdo-bench main.cpp Common.cpp Storm.cpp T23.cpp Shots.cpp Performer.cpp)
  target_link_libraries(mdo-bench PRIVATE milkdobs_engine milkdobs_core milkdobs_warnings)
endif()
