# Comparing two projectM builds

Use this before moving the projectM pin (docs/01 D9a). `compare.py` draws random presets with both builds at frames 1, 10, 60 and 240, and writes figures and contact sheets (A left, B right). Everything renders in hidden windows.

1. Build both versions with fixed random seeds, or no picture ever repeats. In a **copy** of the overlay port, add after `vcpkg_from_github`:
   ```cmake
   vcpkg_replace_string("${SOURCE_PATH}/src/libprojectM/MilkdropPreset/PresetState.cpp" "randomGenerator(randomDevice())" "randomGenerator(12345U)")
   vcpkg_replace_string("${SOURCE_PATH}/src/libprojectM/Renderer/TextureManager.cpp" "rndEngine(rndDevice())" "rndEngine(12345U)")
   ```
   Never ship such a build.
2. Run `python -I compare.py` with the arguments in its docstring.
3. Read the control first (`ctl`: A against A). Some presets are not repeatable even so.
4. Feedback presets drift apart over time. A difference at frame 1 or 10 says more than one at frame 240.
5. For a preset that differs in kind, read the `log 4:` and `log 5:` lines of `mdo-bench --mode shots`: a shader that does not compile is silently replaced by a stock one.
