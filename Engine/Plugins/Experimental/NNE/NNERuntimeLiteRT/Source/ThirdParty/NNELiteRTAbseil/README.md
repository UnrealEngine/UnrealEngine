# NNELiteRTAbseil

NNERuntimeLiteRT-private vendored copy of [abseil-cpp](https://github.com/abseil/abseil-cpp).

## Why a separate copy (not the engine's)

Engine already vendors abseil at `Engine/Source/ThirdParty/abseil/20240722.0/` under the
inline-namespace tag `lts_20240722`. The LiteRT C++ wrappers in the sibling `NNELiteRTCxx`
module pass `absl::Span` / `absl::Status` / `absl::StatusOr` across their public interface,
and those types carry abseil's inline-namespace tag in their mangled names. Two copies
sharing a tag would ODR-collide at link, so we pin our own copy (upstream tag `20250814.1`,
the commit LiteRT was built against) under a unique tag **`lts_litert_2_1_4`**.

The tag encodes the **LiteRT** version that determined this absl pin, not abseil's own
version — it stays stable across our LiteRT-driven vendoring and decoupled from abseil's LTS
cadence. (LiteRT is on v2.1.5 now; the 2.1.4 → 2.1.5 bump reused the same absl pin, so the
tag is unchanged.)

## Layout

```
NNELiteRTAbseil/
├── NNELiteRTAbseil.Build.cs        External module (90 absl_* libs)
├── BuildForUE/{Windows,Android}/   version-agnostic build bats
├── abseil-cpp-20250814.1.zip       upstream source (engine convention: at module root)
└── 20250814.1/                     per-version dir (name = manifest Abseil.Version)
    ├── include/absl/               headers; patched options.h carries lts_litert_2_1_4
    └── lib/{Win64,Android/ARM64}/Release/   prebuilt static libs
```

Versions, URLs and the namespace tag come from `../../ExternalBuild/VersionManifest.txt`
(via `_ReadManifest.bat`) — the bats carry no version literals. `include/` and `lib/` are
checked into P4 so consumers never run the build themselves, same convention as engine's
`abseil/20240722.0/`.

## Re-running the build

Only needed when the toolchain changes (MSVC / Windows SDK / NDK) or the manifest is bumped
(see below). The script header comments document the step-by-step pipeline.

```cmd
BuildForUE\Windows\BuildForWindows.bat
BuildForUE\Android\BuildForAndroid.bat
```

Each is idempotent and fail-closed on a hash mismatch; ~3 minutes for a clean Win64 run.

## Gotchas

Non-obvious things baked into the bats — you'll meet them again at a re-vendor.

**1. Use `-CMakeGenerator=NinjaBuild`, not `Ninja`.** BuildCMakeLib looks up a platform class
named `<Generator>TargetPlatform_<Platform>`; current `++Fortnite+Main` registers
`NinjaBuildTargetPlatform_Win64`. (Engine's own abseil bat still passes `Ninja` and is broken
on main — its libs predate the rename.)

**2. Pass `-TargetRootDir=<abs path>`.** Without it, BuildCMakeLib writes outputs to
`Engine/Source/ThirdParty/<Lib>/<Version>/`, not the plugin tree.

**3. `subst` a free drive to dodge MAX_PATH.** BuildCMakeLib's intermediate `.obj` paths
overflow 260 chars mid-build (`error C1083: Cannot open compiler generated file: ''`,
typically on `hashtablez_sampler_force_weak_definition.cc.obj`). The bat substs Z/Y/X to the
version dir, passes the alias as `-TargetRootDir` / `-TargetLibSourcePath`, and releases it
even on build failure.

**4. Copy headers yourself — there is no `cmake --install`.** BuildCMakeLib runs
`cmake --build` only; `-IncludeOutputPath` is parsed but ignored. The bat robocopies
`*.h *.inc` from `src/absl/` to `include/absl/`, which is where consumers see the patched
`options.h`.

**5. Don't rename the `ABSL_VERSION` bat variable back to `VERSION`.** RunUAT compiles its own
C# automation tools via MSBuild, which imports environment variables as properties — and
`Version` is the well-known one that feeds `AssemblyVersion`. `VERSION=20250814.1` becomes
assembly version `20250814.1.0.0`, whose first component exceeds the UInt16 limit, so RunUAT's
*own* compile fails (CS7034) before the abseil build starts. Only bites when UAT's script
modules are stale, e.g. right after a P4 sync.

## SDK Bump Procedure

When LiteRT bumps its absl pin:

1. **Find the new pin.** Read the commit from the new LiteRT SDK's
   `litert_cc_sdk/abseil-cpp.cmake`; map it to an abseil release tag (vendor by tag, not commit).
2. **Pick the namespace tag** (`Abseil.InlineNamespace`). Bump it only when the *absl pin*
   actually changes; label the new tag with the LiteRT version that drove the change (e.g.
   `lts_litert_2_2_0`). A LiteRT bump that reuses the same pin keeps the tag unchanged — as the
   2.1.4 → 2.1.5 bump did (pin stayed `20250814.1`).
3. **Update the manifest** (`../../ExternalBuild/VersionManifest.txt`): `Abseil.Version` /
   `.Archive` / `.Url`, `.Sha256=TODO_FILL` (the first build prints the real hash to paste back —
   fail-closed until pinned), and `.InlineNamespace`.
4. **Run both bats.** They fetch the new archive, create the new version dir, patch + verify the
   tag, and build. No script edits — the bats are version-agnostic.
5. **Update `NNELiteRTAbseil.Build.cs`**: `Version` field + `Libs[]` (diff the produced lib set;
   expect 1–3 net changes between LTS releases). `BuildLiteRT.bat` fails fast until this matches
   the manifest.
6. **Verify** the tag took: `dumpbin /symbols <ver>\lib\Win64\Release\absl_status.lib | findstr
   lts_litert_` → ~1000+ symbols carrying the tag.
7. **Delete the old version dir + zip** once `NNELiteRTCxx` consumers migrate and tests pass.
