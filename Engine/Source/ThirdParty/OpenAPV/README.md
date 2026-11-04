# OpenAPV

[OpenAPV](https://github.com/AcademySoftwareFoundation/openapv) is the reference implementation of the APV video
codec. UE uses it through the `UEOpenAPV` module, in TmvMedia's ApvMedia module and in APVDecoderElectra.

## Layout

- `Deploy/include/oapv/oapv.h`: the public header. Every library below must be built from source with this exact
  header; the TMV code calls functions that only exist in UE's builds.
- `Deploy/Win64/lib/oapv/oapv.lib`, `Deploy/Mac/lib/oapv/liboapv.a` (universal arm64 + x86_64),
  `Deploy/Unix/<x86_64-unknown-linux-gnu|aarch64-unknown-linux-gnueabi>/lib/oapv/liboapv.a`: static libraries.
- `BuildForUE/`: the Linux build script, the CMake project include both platforms need, and the step that combines
  the Mac architectures into one universal library.

The library source isn't in the depot. UE builds come from a fork of OpenAPV with one tag per UE release (for
example `ue5.8.1`); `<version>` below is that tag.

## Updating the libraries

1. Copy the tag's source into `Engine/Source/ThirdParty/OpenAPV/<version>/`, without `.git` and the test media.
   Don't submit it.
2. Check that `inc/oapv.h` matches `Deploy/include/oapv/oapv.h` (or deploy the new header with all the libraries),
   and that `CMakeLists.txt` only reads `/etc/os-release` inside `if(EXISTS "/etc/os-release")`, so that
   cross-compiling from Windows works.
3. **Linux** (on Windows): set `LINUX_MULTIARCH_ROOT` to the toolchain named by `MainVersion` in
   `Engine/Config/Linux/Linux_SDK.json`, open the two `Deploy/Unix` libraries for edit, then run
   `BuildForUE\BuildForLinux.bat <version>`. In the log, `The C compiler identification is Clang <toolchain version>`
   must appear for both architectures; anything else means the UE toolchain wasn't used. The build is
   deterministic.
4. **Mac** (on a Mac with Xcode): build each architecture separately, since the library picks its SIMD sources from
   the target processor. For `<arch>` in `arm64` and `x86_64`:
   ```
   Engine/Build/BatchFiles/RunUAT.sh BuildCMakeLib -TargetPlatform=Mac -TargetArchitecture=<arch> -TargetLib=OpenAPV
     -TargetLibVersion=<version> -TargetConfigs=Release -LibOutputPath=lib/<arch> -CMakeGenerator=Xcode -MakeTarget=oapv
     -SkipCreateChangelist -CMakeAdditionalArguments="-DOAPV_BUILD_SHARED_LIB=OFF -DOAPV_BUILD_APPS=OFF
     -DENABLE_TESTS=OFF -DCMAKE_OSX_DEPLOYMENT_TARGET=<minimum macOS>
     -DCMAKE_PROJECT_INCLUDE=<absolute path to>/BuildForUE/OpenAPVProjectInclude.cmake"
   ```
   Then `BuildForUE/MakeMacUniversal.sh Engine/Source/ThirdParty/OpenAPV/<version>/lib <output folder>` combines them
   and prints the architectures and the minimum macOS of every object. Copy `<output folder>/liboapv.a` to
   `Deploy/Mac/lib/oapv/`.
5. **Minimum macOS**: build for the lowest `DeploymentTarget` in `Engine/Config/Mac/Mac_SDK.json` among the streams
   the library ships to. A library built for an older macOS links cleanly into newer targets; the reverse makes the
   linker warn and the binaries require the newer macOS.
6. **Win64** is built with the fork's own `build.bat` from the same commit.
7. Test: `System.Plugins.TmvMedia.ApvMedia.RoundTrip` encodes and decodes a frame through ApvMedia and fails on a
   broken library, a wrong SIMD path or a header mismatch. Run it on every platform whose library changed.
8. Update the version in the `.tps` file.
