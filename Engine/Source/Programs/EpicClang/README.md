---
name: 'EpicClang'
purpose: 'Epic-customized Clang/LLVM toolchain, hosting the AutoRTFM and EpicTSAN instrumentation and the -Wunreal-engine convention diagnostics.'
status: 'production'
---

## Purpose

The toolchain builds pinned upstream LLVM releases, each carrying a small patch series, with almost all Epic logic out-of-tree.
One deployment serves every host and target, and covers the compiler driver, clangd and the compiler-rt runtimes together.

## Usage Notes

- Consumers never build this. The compiler is deployed as binaries in P4, and building it is only for work on the compiler itself.
- UnrealBuildTool keys its local and Unreal Build Accelerator caches on the deployed `BuildId`, which hashes `CMake/`, `Patches/` and `Source/`. A change confined to `build.go`, such as a compiler flag, therefore leaves the id alone, and artifacts compiled by the previous compiler survive it.

## Testing

- Compiler behavior is covered by the FileCheck lit suite in [Lit/](Lit/), which runs for the native Windows x64 host alone. The cross-built Windows arm64 and Linux hosts and the Mac-built macOS hosts are never executed, so a change specific to one of them needs validating by hand.
- Runtime behavior of the instrumentation is deliberately not covered here. It belongs to the runtime and its suites, starting with [AutoRTFMTests](../AutoRTFMTests).
- Tests follow [Docs/StyleGuide.md](Docs/StyleGuide.md).

## Adding new code

- The bulk of new code belongs under `Source/`. A patch should carry no more than the hooks that reach it, so that the LLVM source tree stays as close to upstream as the feature allows.
- Upstream LLVM changes are grouped one patch file per feature rather than one per change.
- Make an upstream change by committing it in the synced source tree and letting `build.go` export the patch, rather than hand-writing a patch file.

## Deviations

- This is not a UE module, so there is no `.Build.cs` and UnrealBuildTool plays no part in building it. It is a CMake and Ninja build of LLVM instead, driven by a Go tool so that a single script can patch, build, test and deploy across every host.
- Epic feature code lives outside the LLVM source tree and is pulled into upstream libraries by patched `CMakeLists.txt` entries. Holding the upstream edits down to hooks is what keeps the patch series straightforward to re-apply to a new LLVM release.
- Windows images carry a hash of their own contents in the COFF `TimeDateStamp` rather than a wall-clock time. The build stays reproducible that way, while every distinct image still gets a Symbol Server key of its own.

## See also

- [Docs/EpicClang.md](Docs/EpicClang.md) — toolchain layout, the build, test and deploy pipeline, and the crash symbolizer.
- [Docs/AutoRTFM.md](Docs/AutoRTFM.md) — design of the AutoRTFM compiler instrumentation.
- [Docs/EpicTSAN.md](Docs/EpicTSAN.md) — design of the EpicTSAN instrumentation.
- [Docs/StyleGuide.md](Docs/StyleGuide.md) — comment, documentation and lit test conventions for this tree.
- [../../Runtime/AutoRTFM](../../Runtime/AutoRTFM) — the runtime the AutoRTFM instrumentation emits calls into, and the owner of the `.aem` mappings.
