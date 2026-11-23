This folder contains code to build UbaStaticStub.bin, a freestanding ELF blob that UbaStaticPatcher injects into statically-linked Linux binaries (Go compile/link, AOSP build tools, glibc-static clang, etc.) so UBA can intercept their I/O without going through ld.so.

To build the stub blob, run Build.sh from wsl or a linux machine. Outside an engine, set UBA_ENGINE_ROOT to the directory that contains Engine/

  bash Build.sh
  UBA_ENGINE_ROOT=/path/to/engine bash Build.sh

No toolchain needs to be installed: Build.sh uses the engine's own linux toolchain when it can find one, in the same order
as UBT uses for the other UBA Linux binaries. It looks for the MainVersion from Engine/Config/Linux/Linux_SDK.json under
UE_SDKS_ROOT/HostLinux/Linux_x64 first, then at LINUX_MULTIARCH_ROOT. Then it looks for the MainVersion under
../AutoSDK/HostLinux/Linux_x64 next to the engine root, Engine/Extras/ThirdPartyNotUE/SDKs/HostLinux/Linux_x64 and
~/UnrealToolchains. After that it takes the newest version under UE_SDKS_ROOT/HostLinux/Linux_x64,
../AutoSDK/HostLinux/Linux_x64 and ~/UnrealToolchains. It prints which toolchain it picked. If none of those exist it falls
back to clang/lld/llvm on PATH (sudo apt install --yes clang lld llvm python3, or the equivalent). python3 is always needed.

Inside an engine, the blob is the same on every machine with the MainVersion toolchain, because source paths are mapped to
relative ones. Set UBA_STUB_REQUIRE_ENGINE_TOOLCHAIN=1 to fail instead of building with another toolchain. In that mode only
the MainVersion folders count, so a LINUX_MULTIARCH_ROOT at another version does not hide an installed MainVersion.

Any recent clang with lld plus objcopy/nm/readelf works. Individual tools can be pointed somewhere else with the CLANG,
CLANGXX, LD, OBJCOPY, LLVMNM and LLVMREADELF environment variables. Note that the engine toolchain ships objcopy, nm and
readelf only under their binutils names (x86_64-unknown-linux-gnu-nm etc), which Build.sh accepts.

The blob is toolchain-sensitive in one respect: it is injected into binaries built by other compilers, and the code
generation choices that matter are pinned by the flags in Build.sh (no vectorization, stack realignment, no red zone,
NDEBUG). After changing toolchain, run UbaTest plus at least one patched Go binary.

Inside an engine, output lands at Engine/Binaries/Linux/UnrealBuildAccelerator/UbaStaticStub.bin. The UBA binary build runs
Build.sh and delivers the blob with the other UBA Linux binaries, so a source change does not need to include it.
Outside an engine, output lands at ../Binaries/Linux/UnrealBuildAccelerator/UbaStaticStub.bin, next to the other UBA Linux binaries.
