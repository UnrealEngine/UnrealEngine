# NNERuntimeLiteRT — ExternalBuild cheatsheet

Builds the LiteRT third-party deliverables — the runtime DLL/.so, the Win64 import lib,
and the abseil + C++ consumer libs — then stages them into the plugin tree.

**Build host: Windows / Win64 only.** Default target is Win64; other targets cross-build
from the same Windows host.

Everything runs through one front door, and every version/URL/SHA lives in one manifest:

```bat
Scripts\Windows\BuildAndInstallLiteRT.bat [options]
```
- Pins: **`VersionManifest.txt`** — the single source of truth. Never hard-code a version in a script.
- Vendored-header patches: **`Patch\`** (see `Patch\README.md`).

---

## TL;DR

```bat
:: rebuild Win64, stage into the tree, no Perforce
Scripts\Windows\BuildAndInstallLiteRT.bat -stage-only

:: build only (skip install / P4)
Scripts\Windows\BuildAndInstallLiteRT.bat -build

:: force a from-scratch rebuild, preview without touching anything
Scripts\Windows\BuildAndInstallLiteRT.bat -clean -dry-run

:: just re-check the deliverables exist + match their SHA pins
Scripts\Windows\VerifyArtifacts.bat Win64

:: LiteRT AOT host set (LiteRtAot.dll + LiteRt.dll; no vendor SDK needed)
Scripts\Windows\BuildAndInstallLiteRT.bat -platform AotHost -build

:: Qualcomm cook set (vendor compiler plugin + QAIRT host DLLs; needs QAIRT_SDK_ROOT)
Scripts\Windows\BuildAndInstallLiteRT.bat -platform AotHostQualcomm -build
```

---

## Upgrade LiteRT (e.g. v2.1.5 → v2.2.0)

1. **Edit `VersionManifest.txt`** — set the new `LiteRT.GitTag` and new `*.Url`s, and set
   `LiteRT.GitCommitSha` and every changed `*.Sha256` to `TODO_FILL`.
2. **Re-vendor the C++ SDK:**
   ```bat
   Scripts\Windows\VendorCcSdk.bat
   ```
   First run downloads the zip, prints its real sha256, and fails (TODO_FILL = fail-closed).
   Paste the hash into the manifest, re-run, then `p4 reconcile` the two `litert\` trees
   + `litert_cc_sdk.zip`.
3. **Regenerate the Qualcomm SoC table header.** Needs the pinned clone at
   `Intermediate\LiteRTExternalBuild\litert-org`; the prebuilt Win64/Android path never creates it, so run a
   from-source target once first (for example `Scripts\Windows\BuildAndInstallLiteRT.bat -platform AotHost -build`)
   and paste the commit it prints into `LiteRT.GitCommitSha`:
   ```bat
   Scripts\Windows\GenerateQualcommSocTable.bat
   Scripts\Windows\VerifyArtifacts.bat AndroidQualcomm
   ```
   The header is generated from the clone's compiler SoC table
   (`litert\vendors\qualcomm\core\schema\soc_table.cc`, the only source) filtered to the staged Android
   skel/stub pairs. Then `p4 reconcile`
   `Source\NNERuntimeLiteRT\Private\NNERuntimeLiteRTNpuQualcommSocTable.h`. Same two commands after adding or
   removing a `libQnnHtpV<N>{Skel,Stub}.so` pair; `VerifyArtifacts.bat AndroidQualcomm` fails until you do. The
   wrapper refuses a clone that is not at `LiteRT.GitCommitSha`, and a `TODO_FILL` pin.
4. **Bump the version dir** in `Source\ThirdParty\NNELiteRTCxx\NNELiteRTCxx.Build.cs`
   (lib paths track the tag minus the leading `v`). If abseil changed too, update
   `NNELiteRTAbseil.Build.cs` `Version` + `Libs[]`. The build hard-checks both and tells
   you if they drift.
5. **Build + install:**
   ```bat
   Scripts\Windows\BuildAndInstallLiteRT.bat
   ```
   Same paste-back loop for the runtime DLL/.so the first time. Re-run until green; the
   staged files then land in a Perforce CL.

> **`Sha256=TODO_FILL` is a guard, not a mistake** — run once, copy the printed hash, paste
> it, re-run. Nothing is ever built against an unverified download.

_(Building from source also resolves `LiteRT.GitCommitSha` via the same paste-back; not
needed for the Win64/Android prebuilt path.)_

---

## Front-door options

| Option | Effect |
|---|---|
| `-platform <list>` | `Win64` (default) · `Android` · `AotHost` · `AotHostQualcomm` · `Auto` (Win64 + consoles) · `All` (+ Android) · explicit target names — the `AotHost*` tokens are never part of `Auto`/`All` (`AotHostQualcomm` needs the QAIRT SDK, exactly as Android needs the NDK) |
| `-aot-stage-dir <path>` | flat single-dir dev stage for the `AotHost*` tokens (no P4; default = split in-tree staging into the plugin's `Binaries\ThirdParty` homes; a dev/inspection artifact — the UE consumer resolves only the in-tree homes) |
| `-build` / `-install` | run only that phase (default: both) |
| `-stage-only` / `-no-p4` | write artifacts into the tree, skip Perforce |
| `-require-p4` | fail (not warn) if no reachable P4 workspace |
| `-p4-cl <n>` / `-p4-desc "<t>"` | reuse a changelist / set its description |
| `-clean` | wipe each target's deliverable homes first (forces a from-scratch rebuild) |
| `-dry-run` | preview copies / would-open files; no writes, no P4 |
| `-allow-dirty-source` | use a dirty cloned source tree as-is (else it hard-resets to the pinned tag) |
| `-dir <path>` | scratch/build dir (default `<plugin>\Intermediate\LiteRTExternalBuild`) |
| `-help` | full usage |

---

## Scripts

**Run these:**

| Script | Does |
|---|---|
| `BuildAndInstallLiteRT.bat` | front door — parse → preflight → build → install |
| `VendorCcSdk.bat [-verify]` | (re)vendor the C++ SDK source; `-verify` = drift check only |
| `GenerateQualcommSocTable.bat [-verify]` | (re)generate the staged SoC table header from the pinned clone's compiler SoC table (`litert\vendors\qualcomm\core\schema\soc_table.cc`) filtered to the staged Android skel/stub pairs; `-verify` = drift check only (also run by `VerifyArtifacts.bat AndroidQualcomm`; the verify also checks that the UPL copies exactly the .so files in the Qualcomm Android binaries folder) |
| `VerifyArtifacts.bat [Win64\|Android\|AndroidQualcomm\|AotHost\|AotHostQualcomm] [-stage-dir <dir>] [-v]` | assert deliverables exist + SHA pins match; `-stage-dir` = verify a flat AotHost* dev stage instead of the in-tree homes; `AndroidQualcomm` = the Qualcomm Android payload (UPL copy set = binaries folder, staged SoC table header) |
| `BuildLiteRT.bat` / `InstallLiteRT.bat` | the two phases standalone (the front door is preferred) |

**Don't call directly** (helpers): `_ParseArgs` · `_Preflight` · `_ReadManifest` · `_Download` ·
`_BuildHostFlatc`, plus the `*.py` beside them (driven by the bats above).

---

## Prereqs (on host PATH)

`git`, `cmake` (≥ the floor in `VersionManifest.txt`), `ninja`, `python`, VS 2022
`vcvarsall.bat`. Android targets also need an NDK; `AotHostQualcomm` needs the
QAIRT SDK (`QAIRT_SDK_ROOT` env, version + DLL SHA pins in the manifest) —
`AotHost` does not. `_Preflight.bat` checks these and fails early with exactly
what's missing.

## AotHost / AotHostQualcomm (host NPU AOT compiler set)

Two independent pipeline tokens build the cook-box set from source (NPU CMake,
shared isolated `aot-host` build dir) and stage it into the plugin's in-tree
homes. `AotHost` needs no vendor SDK -- the LiteRT half is rebuildable from
LiteRT source alone; only `AotHostQualcomm` requires `QAIRT_SDK_ROOT`:

| Token | Home | Files | Origin |
|---|---|---|---|
| `AotHost` | `Binaries/ThirdParty/NNELiteRTAotHost/Win64` + `Source/ThirdParty/NNELiteRTAotHost/Internal` | `LiteRtAot.dll`, `LiteRt.dll` (separate home from the GCS-prebuilt runtime `libLiteRt.dll` under `NNELiteRT`); `LiteRtAot.h` (the C-ABI header the UBT module compiles consumers against) | LiteRT source |
| `AotHostQualcomm` | `Binaries/ThirdParty/NNELiteRTNpuQualcomm/Win64` | `LiteRtCompilerPlugin_Qualcomm.dll` + `QnnHtp.dll`, `HtpPrepare.dll`, `QnnSystem.dll` | LiteRT source + QAIRT SDK |

The UE editor's cook-time AOT path (`NNERuntimeLiteRTAotCompiler.cpp`, landing with
the UE-side NPU work) resolves both homes from the plugin base dir; it has no env
override (a `-aot-stage-dir` flat stage is a dev artifact UE does not consume).

- Wrapper sources are versioned at `AotCApi\` and copied into the clone's
  `litert\tools\aot_c_api\` at build; the `Patch\Aot\` set (see `Patch\README.md`)
  wires the CMake target + the Windows NPU-compiler fixes. The in-tree stage also
  copies `AotCApi\LiteRtAot.h` into the `NNELiteRTAotHost` module's `Internal\`
  include dir, so the committed header always matches the committed DLLs.
- The two built DLLs are pinned in `VersionManifest.txt` (`AotHost.*.Sha256`) —
  they are submitted as trusted artifacts with no CI rebuild, so the pins are the
  only byte-level provenance check. Rebuild, let `VerifyArtifacts AotHost` print
  the new hashes, paste the pins, submit DLLs + pins together.
- The manifest records the staged set as exact `ReconcileFile=` entries (add/edit
  only, never a delete) — a home can hold already-submitted binaries a directory
  reconcile could open unintended deletes against.

## Good to know

- **The default opens a Perforce CL.** Use `-stage-only` if you only want files in the tree.
- **The manifest is law** — change a version once there; scripts read it, never hard-code it.
- A bad/stale download auto-retries once, then fails; `VerifyArtifacts` pins the runtime by SHA-256.
