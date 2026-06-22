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
```

---

## Upgrade LiteRT (e.g. v2.1.5 → v2.2.0)

1. **Edit `VersionManifest.txt`** — set the new `LiteRT.GitTag` and new `*.Url`s, and set
   every changed `*.Sha256` to `TODO_FILL`.
2. **Re-vendor the C++ SDK:**
   ```bat
   Scripts\Windows\VendorCcSdk.bat
   ```
   First run downloads the zip, prints its real sha256, and fails (TODO_FILL = fail-closed).
   Paste the hash into the manifest, re-run, then `p4 reconcile` the two `litert\` trees
   + `litert_cc_sdk.zip`.
3. **Bump the version dir** in `Source\ThirdParty\NNELiteRTCxx\NNELiteRTCxx.Build.cs`
   (lib paths track the tag minus the leading `v`). If abseil changed too, update
   `NNELiteRTAbseil.Build.cs` `Version` + `Libs[]`. The build hard-checks both and tells
   you if they drift.
4. **Build + install:**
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
| `-platform <list>` | `Win64` (default) · `Android` · `Auto` (Win64 + consoles) · `All` (+ Android) · explicit target names |
| `-build` / `-install` | run only that phase (default: both) |
| `-stage-only` / `-no-p4` | write artifacts into the tree, skip Perforce |
| `-require-p4` | fail (not warn) if no reachable P4 workspace |
| `-p4-cl <n>` / `-p4-desc "<t>"` | reuse a changelist / set its description |
| `-clean` | wipe each target's deliverable homes first (forces a from-scratch rebuild) |
| `-dry-run` | preview copies / would-open files; no writes, no P4 |
| `-offline` | never touch the network (needs a warmed download cache) |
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
| `VerifyArtifacts.bat [Win64\|Android] [-v]` | assert deliverables exist + runtime SHA matches |
| `BuildLiteRT.bat` / `InstallLiteRT.bat` | the two phases standalone (the front door is preferred) |

**Don't call directly** (helpers): `_ParseArgs` · `_Preflight` · `_ReadManifest` · `_Download` ·
`_BuildHostFlatc`, plus the `*.py` beside them (driven by the bats above).

---

## Prereqs (on host PATH)

`git`, `cmake` (≥ the floor in `VersionManifest.txt`), `ninja`, `python`, VS 2022
`vcvarsall.bat`. Android targets also need an NDK. `_Preflight.bat` checks these and fails
early with exactly what's missing.

## Good to know

- **The default opens a Perforce CL.** Use `-stage-only` if you only want files in the tree.
- **The manifest is law** — change a version once there; scripts read it, never hard-code it.
- A bad/stale download auto-retries once, then fails; `VerifyArtifacts` pins the runtime by SHA-256.
