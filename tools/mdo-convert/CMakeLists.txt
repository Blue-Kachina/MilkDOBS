# Makes the .milkdobs pack for the installer (tools/package/New-PresetPack.ps1).
add_executable(mdo-convert main.cpp)
target_link_libraries(mdo-convert PRIVATE milkdobs_core milkdobs_warnings)
