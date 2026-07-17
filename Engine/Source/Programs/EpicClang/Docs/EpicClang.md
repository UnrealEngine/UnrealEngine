# EpicClang Toolchain

Last updated: 2026-07-17

EpicClang is Epic's customized Clang/LLVM toolchain. It is an otherwise-normal
build of Clang, LLD, clangd, and compiler-rt from a pinned upstream LLVM release,
with a small series of patches applied on top and a body of out-of-tree source
that implements Epic-specific compiler features. This document describes the parts
of the toolchain that are common to every hosted feature: what the toolchain is,
how its sources and patches are organized, and how `build.go` builds, tests, and
deploys it.

The compiler-hosted features are documented separately:

- **AutoRTFM** — the transactional-memory compiler instrumentation. See
  [AutoRTFM.md](AutoRTFM.md).
- **EpicTSAN** — the lightweight memory-access instrumentation used for race
  detection. See [EpicTSAN.md](EpicTSAN.md).

## Table of Contents

- [Overview](#overview)
- [Out-of-Tree Sources and LLVM Patches](#out-of-tree-sources-and-llvm-patches)
- [Building the Compiler](#building-the-compiler)
  - [Prerequisites](#prerequisites)
  - [Basic Usage](#basic-usage)
  - [Actions](#actions)
  - [Flags](#flags)
  - [What the Build Does](#what-the-build-does)
  - [Directory Layout](#directory-layout)
  - [PGO (Profile-Guided Optimization)](#pgo-profile-guided-optimization)
  - [Working on LLVM Source Changes](#working-on-llvm-source-changes)

---

## Overview

EpicClang is built and deployed as a single toolchain. Each build produces the
compiler driver, the language server, and the linker for a given host platform,
together with the compiler-rt runtime libraries for every supported target
architecture.

The toolchain is built for four **host** platforms (the machine the compiler
binaries run on) and ships compiler-rt runtimes for four **target**
architectures (the platform the compiled code runs on), spanning
`{windows, linux} x {x64, arm64}` in both dimensions:

| Host | Targets (compiler-rt) |
|------|-----------------------|
| Windows x64 | `x86_64-pc-windows-msvc`, `aarch64-pc-windows-msvc`, `x86_64-unknown-linux-gnu`, `aarch64-unknown-linux-gnueabi` |
| Windows arm64 | (same four target triples) |
| Linux x64 | (same four target triples) |
| Linux arm64 | (same four target triples) |

The per-host binaries produced by the build are:

- `EpicClang-cl.exe` / `EpicClang++` — the compiler driver.
- `EpicClangd.exe` / `EpicClangd` — the language server (with AutoRTFM
  hover/inlay support).
- `lld-link.exe` / `ld.lld` — the linker.
- `llvm-cov.exe`, `llvm-profdata.exe` — coverage tools (Windows only).

All substantive feature code lives out-of-tree; the changes to upstream
LLVM/Clang are kept to a minimal set of hooks delivered as patches (see
[Out-of-Tree Sources and LLVM Patches](#out-of-tree-sources-and-llvm-patches)).

---

## Out-of-Tree Sources and LLVM Patches

The implementation of every hosted feature lives under
`Engine/Source/Programs/EpicClang/Source/`, split into `clang/` and `llvm/`
subtrees with a per-feature subdirectory beneath each (for example
`Source/clang/AutoRTFM/`, `Source/llvm/AutoRTFM/`, and
`Source/llvm/EpicTSAN/`). Each feature's own design document lists its specific
files.

The changes to upstream LLVM/Clang are minimal hooks delivered as a series of
git format-patch files under `Engine/Source/Programs/EpicClang/Patches/LLVM20/`,
one file per logical change (each corresponds to one CL). There are currently
four:

| Patch | Purpose |
|-------|---------|
| `0001-AutoRTFM-core.patch` | AutoRTFM frontend, IR, and pass hooks |
| `0002-AutoRTFM-clangd.patch` | Clangd hover / inlay-hint integration for AutoRTFM |
| `0003-Reproducible-builds.patch` | Reproducible-build fixes |
| `0004-EpicTSAN.patch` | EpicTSAN frontend hooks and pass registration |

The out-of-tree `.cpp` files are compiled into the LLVM/Clang libraries via
`PARTIAL_SOURCES_INTENDED` directives in the patched `CMakeLists.txt` files
(for example `llvm/lib/Transforms/Instrumentation/CMakeLists.txt` and
`clang/lib/AST/CMakeLists.txt`), which spell the paths as
`${EPIC_CLANG_DIR}/Source/...`. Headers are found via the
`${EPIC_CLANG_DIR}/Source` include directory added by
`CMake/InjectIncludeDirectories.cmake`, so both the in-tree hooks and the
out-of-tree sources include them with paths like
`"llvm/<Feature>/<Header>.h"`, with no redirect header or per-feature include
directory required.

`build.go` bidirectionally syncs between the local LLVM source commits and these
patch files, so a feature can be developed either by editing the patched source
tree directly or by editing the patch files (see
[Working on LLVM Source Changes](#working-on-llvm-source-changes)).

---

## Building the Compiler

The EpicClang compiler toolchain is built using a Go build script at
`Engine/Source/Programs/EpicClang/build.go`.

### Prerequisites

- **Go compiler** -- download from https://go.dev/doc/install
- **`UE_SDKS_ROOT`** environment variable -- must point to the UE SDK root directory
- **Perforce (`p4`)** -- required for deployment steps
- **Git** -- required for fetching LLVM source

The script automatically locates other tools (CMake, Ninja, Python) from the UE
engine tree.

### Basic Usage

Run from anywhere within the UE project tree:

```
go run Engine/Source/Programs/EpicClang/build.go
```

This runs the default actions: **build**, **test**, **deploy**.

### Actions

Actions are positional arguments that control which phases to run. If no actions are
specified, the defaults (build, test, deploy) are used. Specify one or more to run
only those phases.

| Action | Default | Description |
|--------|---------|-------------|
| `clean` | no | Deletes build/install/test directories before building |
| `genpgo` | no | Builds a PGO-instrumented compiler, compiles FortniteServer targets with it, and merges the resulting profraw files into profdata |
| `build` | yes | Builds compiler-rt for every target and each host toolchain in `hostsToBuild` (Windows x64/arm64, Linux x64/arm64) |
| `test` | yes | Runs the lit test suite (both with and without `-autortfm-verify`) |
| `deploy` | yes | Copies built binaries to the deployment directories and p4 reconciles them |

Examples:
```bash
# Full rebuild from clean
go run build.go clean build test deploy

# Build only, no tests or deployment
go run build.go build

# Run tests only (assumes a previous build exists)
go run build.go test

# Deploy only (copies previously built artifacts)
go run build.go deploy

# Generate PGO profile data
go run build.go genpgo
```

### Flags

| Flag | Default | Description |
|------|---------|-------------|
| `--verbose` | `false` | Print verbose messages (full build output instead of progress bar) |
| `--build` | `RELEASE` | CMake build type (`RELEASE`, `DEBUG`, etc.) |
| `--version` | `all` | Comma-separated list of LLVM versions to build (e.g., `20`, `llvm-20`). Default builds all versions. |
| `--force-deploy` | `false` | Deploy even if the build type is not RELEASE |

Examples:
```bash
# Debug build
go run build.go --build DEBUG build

# Verbose output
go run build.go --verbose build

# Build specific LLVM version
go run build.go --version 20 build
```

### What the Build Does

The build script performs these steps in order:

1. **Sync LLVM source** -- Fetches LLVM from `github.com/llvm/llvm-project.git` at
   the tag specified for the version (currently `llvmorg-20.1.8` for LLVM 20). The
   source is checked out to `Engine/Intermediate/EpicClang/llvm-20/source/`. The
   script then applies the series of patch files from `Engine/Source/Programs/EpicClang/Patches/LLVM20/`
   (one git format-patch file per logical change) on top of the tag. Each patch
   corresponds to one CL; currently there are four: `0001-AutoRTFM-core.patch`,
   `0002-AutoRTFM-clangd.patch`, `0003-Reproducible-builds.patch`, and
   `0004-EpicTSAN.patch`. The script bidirectionally syncs between the local source
   commits and the P4 patch files (source changes export new patches; patch file
   changes re-apply to the source), tracking each patch's content by SHA256 hash
   in a `source-patch-cache.json` file in the intermediate directory.

2. **Sync rpmalloc** -- Fetches rpmalloc 1.4.5 from GitHub. Used as
   `LLVM_INTEGRATED_CRT_ALLOC` for improved Windows build performance (release
   builds only).

3. **Build compiler-rt** -- Builds runtime libraries for four target
   architectures:
   - `x86_64-pc-windows-msvc`
   - `aarch64-pc-windows-msvc`
   - `x86_64-unknown-linux-gnu`
   - `aarch64-unknown-linux-gnueabi`

4. **Build Clang host toolchains** -- Builds Clang, LLD, and clang-tools-extra
   (for clangd) once per host in `hostsToBuild`. A host is the platform the
   compiler binaries run on: Windows x64, Windows arm64, Linux x64, and Linux
   arm64. The Windows x64 host is built natively with a bootstrap Clang from
   `$UE_SDKS_ROOT`; the other three are cross-built from that same x64 machine
   and reuse its native LLVM tools (tblgen, etc.) via `-DLLVM_NATIVE_TOOL_DIR`.
   The Windows arm64 host uses the aarch64 import libraries and
   `CrossCompileForWindowsArm64Toolchain.cmake`; the Linux hosts use the
   CarefullyRedist cross toolchain and `CrossCompileForLinuxToolchain.cmake`,
   with the target triple, sysroot, and zlib flavor selected by host
   architecture. Key CMake settings common to all hosts:
   - LLVM projects: `clang;lld;clang-tools-extra`
   - Targets: `AArch64;X86`
   - `-DEPIC_CLANG_DIR=<path>` -- points to `Engine/Source/Programs/EpicClang/`; the
     patched `CMakeLists.txt` files spell out-of-tree source paths as
     `${EPIC_CLANG_DIR}/Source/...`
   - `-DCMAKE_PROJECT_LLVM_INCLUDE=.../InjectIncludeDirectories.cmake` -- injects
     include paths for the out-of-tree headers

   The Windows hosts additionally use the PGO profile data if available
   (`llvm20-instrumented.profdata`, generated once on x64 and reused by the
   arm64 host), static CRT linkage (`/MT`), and PDB generation for release
   builds. The native Windows x64 host also links the rpmalloc CRT allocator
   for build performance.

5. **Run tests** -- Executes the lit test suite in `Engine/Source/Programs/EpicClang/Lit/` twice:
   - Once with `-autortfm-verify` enabled (full verification)
   - Once without verification

   The suite covers all hosted features (AutoRTFM and EpicTSAN). Tests run only
   for the native Windows x64 host; the cross-built hosts cannot execute on the
   build machine.

6. **Deploy** -- Copies the built binaries to the deployment directories, one
   root per host operating system:
   - Windows: `Engine/Binaries/Win64/EpicClang/<version>/`
   - Linux: `Engine/Binaries/Linux/EpicClang/<version>/`

   Beneath each root the layout is keyed by architecture. Each host's compiler
   binaries live under `bin/<hostArch>` (`bin/x64`, `bin/arm64`), the shared
   clang resource headers under `include`, and the per-target compiler-rt
   runtimes under `lib/<targetArch>`. The per-host binaries are:
   - `EpicClang-cl.exe` / `EpicClang++` (the compiler)
   - `EpicClangd.exe` / `EpicClangd` (language server with AutoRTFM hover/inlay support)
   - `lld-link.exe` / `ld.lld` (linker)
   - `llvm-cov.exe`, `llvm-profdata.exe` (coverage tools, Windows only)

### Directory Layout

```
Engine/Intermediate/EpicClang/
  llvm-repo/                          # Clean LLVM git checkout (fetch-only)
  rpmalloc/                           # rpmalloc source
  llvm-20/
    source/                           # LLVM source with patches applied
    compiler-rt-release/
      build/<triple>/                 # compiler-rt build artifacts, per target triple
      install/<triple>/               # compiler-rt install, per target triple
    clang-release/
      build/<host>/                   # Clang build, per host flavor (e.g. windows-x64,
                                      #   windows-arm64, linux-x64, linux-arm64)
      install/<host>/                 # Clang install, per host flavor
      test/windows-x64/               # Test output (native host only)

Engine/Source/Programs/EpicClang/
  build.go                            # Build script
  build.bat                           # Convenience wrapper around build.go
  CMake/                              # CMake toolchain and include-injection files
  Docs/                               # Compiler design docs (this file)
  Lit/                                # Lit test suite (AutoRTFM/ and EpicTSAN/)
  Patches/LLVM20/                     # Per-CL git format-patch files for LLVM
    0001-AutoRTFM-core.patch
    0002-AutoRTFM-clangd.patch
    0003-Reproducible-builds.patch
    0004-EpicTSAN.patch
  ProfData/
    llvm20-instrumented.profdata      # PGO profile data
  Source/
    clang/AutoRTFM/                   # Out-of-tree Clang sources (AutoRTFM)
    llvm/AutoRTFM/                    # Out-of-tree LLVM sources (AutoRTFM)
    llvm/EpicTSAN/                    # Out-of-tree LLVM sources (EpicTSAN)

Engine/Binaries/Win64/EpicClang/<version>/  # Windows deployment
  bin/x64/                                   #   Windows x64 host compiler binaries
  bin/arm64/                                 #   Windows arm64 host compiler binaries
  include/                                   #   shared clang resource headers
  lib/x64/  lib/arm64/                       #   per-target compiler-rt runtimes
Engine/Binaries/Linux/EpicClang/<version>/  # Linux deployment
  bin/x64/  bin/arm64/                       #   Linux host compiler binaries
  include/                                   #   shared clang resource headers
  lib/x64/  lib/arm64/                       #   per-target compiler-rt runtimes
```

### PGO (Profile-Guided Optimization)

The build supports PGO to optimize the compiler itself:

1. Run `go run build.go genpgo` to:
   - Build a PGO-instrumented version of Clang
   - Temporarily deploy it
   - Compile FortniteServerVkPlay for Win64 and LinuxArm64 (Shipping) to collect
     profiles
   - Merge the `.profraw` files into `llvm20-instrumented.profdata`
2. Subsequent `build` runs will automatically use the profdata if it exists.

### Working on LLVM Source Changes

The build script bidirectionally syncs between the local LLVM source tree
(`Engine/Intermediate/EpicClang/llvm-20/source/`) and the patch files in
`Engine/Source/Programs/EpicClang/Patches/LLVM20/`. Each patch file corresponds to one
commit on top of the upstream LLVM tag.

- **Edit LLVM source directly** in the `source/` directory and commit with a
  descriptive message. On the next build, the script detects the new commit and
  exports it as a new numbered patch file to the P4 patch directory.
- **Edit a patch file** (e.g., from a p4 sync). On the next build, the script
  detects the change, resets the source to the tag, and re-applies all patches.
- If **both** a source commit and its corresponding patch file have changed, the
  script errors and requires manual resolution.
- To **add a new patch**: make your changes in the source checkout, commit them,
  then run `go run build.go` — the script exports the new commit as a patch file
  and reconciles it.
