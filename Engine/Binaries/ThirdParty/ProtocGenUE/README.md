# ProtocGenUE prebuilt binaries

`ProtocGenUE` is the protoc plugin (protoc-gen-ue) that generates UE-native C++ from `.proto` files.
It is built from `Engine/Source/Programs/ProtocGenUE`. These binaries are checked in so build agents
and precompiled-binary users do not need to build it.

## Rebuild after changing the generator

Run from the workspace root, copy only the executable (no pdb/debug/sym/target), then `p4 edit` and submit:

- Win64: `Engine\Build\BatchFiles\RunUBT.bat ProtocGenUE Win64 Development`
  - copy `Engine\Binaries\Win64\ProtocGenUE.exe` to `Win64\ProtocGenUE.exe` here
- Linux (cross-compile): `Engine\Build\BatchFiles\RunUBT.bat ProtocGenUE Linux Development`
  - copy `Engine/Binaries/Linux/ProtocGenUE` to `Linux/ProtocGenUE` here, then strip it with the Linux toolchain:
    `<LINUX_MULTIARCH_ROOT>/x86_64-unknown-linux-gnu/bin/llvm-objcopy.exe --strip-all Linux/ProtocGenUE`
    (`file` must report `stripped`)
- Mac: built on a Horde Mac agent by the BuildGraph script `Engine/Restricted/NotForLicensees/Build/ProtocGenUEPrebuilt.xml`
  (`-Target="ProtocGenUE Mac Build and Validate"`). The node runs `RunUBT ProtocGenUE Mac Development`, `strip -x`,
  checks `lipo -info` and `minos 14.0`, and attaches the binary to the job logs (`ProtocGenUE-Mac/ProtocGenUE`)
  - copy that binary to `Mac/ProtocGenUE` here

The prebuilts here and the Linux protoc binaries (`Engine/Source/ThirdParty/Protobuf/30.0/bin/Unix/...`, also
stripped with `llvm-objcopy --strip-all`) are type `binary+Sx` (only the head revision is stored).

The Mac binary is universal (arm64 + x86_64) with a macOS 14.0 minimum (`MacPlatform.BuildTargetVersionOverride`
in ProtocGenUE.Target.cs), because Horde Mac build agents run macOS 14. Check with `otool -l ProtocGenUE | grep -A4 LC_BUILD_VERSION`
(expect `minos 14.0`). The current Mac binary was built on a Horde macOS 14 agent.

## UBT lookup order (ProtoExecution.GetUePluginPath)

The choice is deterministic (no timestamp comparison):

1. Prebuilt `Engine/Binaries/ThirdParty/ProtocGenUE/<Win64|Linux|Mac>/ProtocGenUE`, if present.
2. Locally built `Engine/Binaries/<Platform>/ProtocGenUE`, only when the prebuilt is absent.
3. Otherwise UBT fails with a BuildException.

A locally built binary is therefore not used while the prebuilt exists: after changing the generator,
copy the new executable over the prebuilt (above) before building modules that generate code.

The chosen path is baked into the cached makefile. UBT tracks the chosen binary and every higher-priority
candidate as makefile dependencies, even when missing: with the prebuilt present, the makefile is rebuilt
when the prebuilt changes or is deleted; with the prebuilt absent (local fallback), UBT treats the missing
prebuilt as deleted and recreates the makefile on every build ("ProtocGenUE deleted"), so a prebuilt synced
later is picked up. Sync the prebuilt to avoid that cost.
