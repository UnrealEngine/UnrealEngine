# EpicTSAN Compiler Design

Last updated: 2026-07-17

This document describes the Clang and LLVM modifications that implement **EpicTSAN**,
a lightweight memory-access instrumentation feature hosted by the EpicClang compiler
toolchain. EpicTSAN is independent of AutoRTFM (see [AutoRTFM.md](AutoRTFM.md)) but ships
in the same compiler and shares its out-of-tree source convention and build/patch
workflow, which are documented in [EpicClang.md](EpicClang.md).

## Table of Contents

- [Overview](#overview)
- [Enabling EpicTSAN](#enabling-epictsan)
- [Compilation Model](#compilation-model)
- [Instrumented Operations](#instrumented-operations)
- [The Instrumentation Pass](#the-instrumentation-pass)
  - [MSVC std::atomic Pre-Pass](#msvc-stdatomic-pre-pass)
  - [Main Pass](#main-pass)
  - [VPtr / TBAA Detection](#vptr--tbaa-detection)
  - [Stack Optimization](#stack-optimization)
- [Supporting CodeGen Changes](#supporting-codegen-changes)
- [AutoRTFM Integration](#autortfm-integration)
- [The Runtime](#the-runtime)
- [Out-of-Tree Sources](#out-of-tree-sources)
- [Platform Support](#platform-support)
- [Building and Testing](#building-and-testing)

---

## Overview

EpicTSAN inserts callbacks around every heap load, store, atomic operation, and
function entry/exit so that a custom runtime can detect data races and other
concurrency issues at lower overhead than the upstream ThreadSanitizer (TSan).

Unlike TSan, EpicTSAN is *not* a sanitizer in the `-fsanitize=` sense — it is a
dedicated LLVM transform pass (`CustomMemoryInstrumentationPass`) gated behind the
`-fepictsan` driver flag and wired into the optimization pipeline by Clang's
CodeGen. The emitted `__Instrument_*` callbacks are resolved at link time against
the `Instrumentation` runtime module (see [The Runtime](#the-runtime)).

All EpicTSAN changes to upstream LLVM/Clang are minimal hooks delivered by
`Engine/Source/Programs/EpicClang/Patches/LLVM20/0004-EpicTSAN.patch`; the
substantive pass implementation lives out-of-tree under
`Engine/Source/Programs/EpicClang/Source/llvm/EpicTSAN/` (see
[Out-of-Tree Sources](#out-of-tree-sources)).

---

## Enabling EpicTSAN

**Flag:** `-fepictsan` / `-fno-epictsan` (default off)
- Defined in `clang/include/clang/Driver/Options.td` via `BoolFOption<"epictsan", ...>`,
  available as a `-cc1`, clang-driver, and clang-cl (`CLOption`) flag.
- Sets `LangOpts.EpicTSAN` (defined in `clang/include/clang/Basic/LangOptions.def`).
- Forwarded from the driver to `-cc1` by `clang/lib/Driver/ToolChains/Clang.cpp`.

EpicTSAN is independent of `-fautortfm`; either, both, or neither may be enabled. When
both are enabled the same compiler invocation performs AutoRTFM transformation and
EpicTSAN instrumentation, and the `__Instrument_*` callbacks are made AutoRTFM-safe (see
[AutoRTFM Integration](#autortfm-integration)).

UnrealBuildTool passes `-fepictsan` to the EpicClang toolchain when a build requests
instrumentation.

---

## Compilation Model

```
Source Code
    |
    v
[Clang Frontend]  (-fepictsan -> LangOpts.EpicTSAN)
    |  Enables TBAA unconditionally (needed even at -O0)
    |  Hardens MSVC static-local-init guards (acquire loads + release barrier)
    v
[LLVM IR]
    |
    v
[CustomMemoryInstrumentationPass(MSVCStandardLibPrepass = true)]
    |  registerPipelineStartEPCallback (before optimization)
    |  Instruments MSVC std::atomic<T> member calls by demangled-name match
    v
[Standard LLVM Optimization Pipeline]
    v
[CustomMemoryInstrumentationPass(MSVCStandardLibPrepass = false)]
    |  registerOptimizerLastEPCallback (after optimization)
    |  Instruments IR-level loads/stores/atomics/mem intrinsics + func entry/exit
    v
[Object Code with __Instrument_* callbacks]
```

Both pass registrations are added in `clang/lib/CodeGen/BackendUtil.cpp` inside the
`if (LangOpts.EpicTSAN) { ... }` block.

---

## Instrumented Operations

| Operation | Callback |
| --------- | -------- |
| Load from heap/captured pointer | `__Instrument_Load(i64 addr, i32 size)` |
| Store to heap/captured pointer | `__Instrument_Store(i64 addr, i32 size)` |
| Range load (memcpy/memmove source) | `__Instrument_LoadRange(i64 addr, i32 size)` |
| Range store (memcpy/memmove/memset dest) | `__Instrument_StoreRange(i64 addr, i32 size)` |
| VPtr load | `__Instrument_VPtr_Load(ptr)` |
| VPtr store | `__Instrument_VPtr_Store(ptr, ptr val)` |
| Atomic load | `__Instrument_AtomicLoad_<type>(ptr, i8 order)` |
| Atomic store | `__Instrument_AtomicStore_<type>(ptr, <type> val, i8 order)` |
| Atomic exchange | `__Instrument_AtomicExchange_<type>(ptr, <type> val, i8 order)` |
| Atomic compare-exchange | `__Instrument_AtomicCompareExchange_<type>(ptr, ptr expected, <type> val, i8 succ_order, i8 fail_order)` |
| Atomic fetch-add / -sub / -and / -or / -xor (RMW) | `__Instrument_AtomicFetchAdd_<type>(ptr, <type> val, i8 order)` (and analogous) |
| Function entry | `__Instrument_FuncEntry(ptr pc)` |
| Function exit | `__Instrument_FuncExit()` |

`<type>` is the access width (`int8` / `int16` / `int32` / `int64`). The `i8 order`
argument encodes the C++ memory order (`relaxed`, `consume`, `acquire`, `release`,
`acq_rel`, `seq_cst`) mapped from the LLVM `AtomicOrdering`.

Functions that receive instrumentation are tagged with the `SanitizeThread` attribute
so later passes do not speculate loads/stores across the inserted callbacks. The
`__Instrument_*` declarations themselves are marked `nounwind`, `noinline`, and
`DisableSanitizerInstrumentation` so they are never instrumented recursively.

---

## The Instrumentation Pass

`CustomMemoryInstrumentationPass` (a `PassInfoMixin` module pass) runs in two modes,
selected by its `MSVCStandardLibPrepass` constructor argument. Both modes share the
data structures in `CustomMemoryInstrumentation.h` (`AtomicCallSite`,
`AtomicCallSiteType`, `CustomMemoryInstrumentationOptions`).

### MSVC std::atomic Pre-Pass

Registered at **pipeline start** (`MSVCStandardLibPrepass = true`), before
optimization inlines and erases the MSVC standard-library atomic wrappers. The pass
matches calls to MSVC STL atomic members by demangled name using a set of
`llvm::Regex` patterns covering `std::_Atomic_storage`, `std::_Atomic_integral`,
`std::_Atomic_pointer`, and `std::atomic<T>` conversion operators (load / store /
exchange / compare_exchange / fetch_*). Each match is converted into the appropriate
`__Instrument_Atomic*` callback.

Care is taken to avoid false positives — e.g. distinguishing `std::atomic_ref<T>`
from `std::atomic<T>` so the correct memory location is instrumented, and rejecting
lambda conversion-operator names that merely resemble the atomic patterns. Pointee
sizes for RMW operations are cached.

### Main Pass

Registered at **optimizer-last** (`MSVCStandardLibPrepass = false`), after
optimization. It walks the IR and instruments:

- Plain `load` / `store` instructions to heap/captured memory (`__Instrument_Load` /
  `__Instrument_Store`).
- `llvm.memcpy` / `llvm.memmove` / `llvm.memset` intrinsics (`__Instrument_LoadRange` /
  `__Instrument_StoreRange`).
- IR-level atomics: `load atomic`, `store atomic`, `atomicrmw`, `cmpxchg`
  (`__Instrument_Atomic*`).
- Function entry and every exit (`__Instrument_FuncEntry` / `__Instrument_FuncExit`),
  using `EscapeEnumerator` to cover normal and exceptional exits.

### VPtr / TBAA Detection

Loads and stores of C++ virtual-table pointers are routed to the dedicated
`__Instrument_VPtr_Load` / `__Instrument_VPtr_Store` callbacks. They are identified via
TBAA (Type-Based Alias Analysis) metadata, which is why the frontend forces TBAA on
whenever EpicTSAN is enabled (see [Supporting CodeGen Changes](#supporting-codegen-changes)).

### Stack Optimization

Loads and stores to non-captured local (stack) variables are not instrumented, matching
the same escape-analysis heuristic (`llvm::PointerMayBeCaptured` /
`MemoryBuiltins`) used by the AutoRTFM closed instrumentation. Freshly heap-allocated
memory that has not yet escaped is likewise skipped.

---

## Supporting CodeGen Changes

Two frontend changes (in `0004-EpicTSAN.patch`) make the IR analyzable by the pass:

- **Unconditional TBAA** (`clang/lib/CodeGen/CodeGenModule.cpp`): TBAA is normally only
  emitted at `-O1`+ (or for TSan/TySan). EpicTSAN needs TBAA even at `-O0` to detect
  vtable-pointer accesses, so `LangOpts.EpicTSAN` is added to the condition that
  constructs `CodeGenTBAA`.

- **MSVC static-init-guard hardening** (`clang/lib/CodeGen/MicrosoftCXXABI.cpp`): under
  EpicTSAN the guard-variable loads in `EmitGuardedInit` use `Acquire` ordering instead
  of `Unordered`, and a `SequentiallyConsistent` `cmpxchg` is emitted after the
  initializer to provide a release barrier on the guard. This gives other threads a
  well-defined acquire/release edge across function-local-static initialization, which
  the race detector would otherwise flag.

---

## AutoRTFM Integration

`CustomMemoryInstrumentation.cpp` compiles with `LLVM_HAS_AUTORTFM` defined (set by
`CMake/InjectIncludeDirectories.cmake`) in the EpicClang build. When AutoRTFM is also
active, the `__Instrument_*` runtime functions are stamped with
`autortfm_mode_internal` (from `AutoRTFM/Constants.h`) so AutoRTFM does not generate
closed (transactional) clones of them and calls them directly from closed code. The
`Lit/EpicTSAN/AutoRTFMInternal.cpp` test guards this behavior.

---

## The Runtime

The compiler only emits calls to the `__Instrument_*` symbols; their implementations
live in the `Instrumentation` runtime module at
`Engine/Source/Runtime/Instrumentation/`. UnrealBuildTool injects this module as a
dependency of every other module when a build requests instrumentation, and adds its
public/internal include paths to the compile environment. The runtime is independent of
this compiler change and is not part of the EpicClang toolchain.

---

## Out-of-Tree Sources

| Path | Purpose |
|------|---------|
| `Source/llvm/EpicTSAN/CustomMemoryInstrumentation.h` | Pass declaration + `AtomicCallSite` / options data structures |
| `Source/llvm/EpicTSAN/CustomMemoryInstrumentation.cpp` | Pass implementation (two-phase instrumentation, MSVC std::atomic regexes, TBAA vptr detection, AutoRTFM integration) |
| `Lit/EpicTSAN/` | FileCheck-based lit tests |

The `.cpp` is compiled into `LLVMInstrumentation` via the patched
`llvm/lib/Transforms/Instrumentation/CMakeLists.txt`, which lists it by absolute path
(`"${EPIC_CLANG_DIR}/Source/llvm/EpicTSAN/CustomMemoryInstrumentation.cpp"`) under
`PARTIAL_SOURCES_INTENDED`, exactly like the AutoRTFM out-of-tree sources. The header is
found via the `${EPIC_CLANG_DIR}/Source` include directory added by
`CMake/InjectIncludeDirectories.cmake`, so both `BackendUtil.cpp` and the `.cpp` include
it as `"llvm/EpicTSAN/CustomMemoryInstrumentation.h"`. No redirect header or per-feature
include directory is required.

---

## Platform Support

The pass operates on LLVM IR and is architecture-independent. Concretely:

- The MSVC std::atomic pre-pass and the MSVC static-init-guard hardening specifically
  support **Windows / MSVC STL** targets, and UBT enables `-fepictsan` on the Windows
  EpicClang (`EpicClang-cl`) toolchain when instrumentation is requested.
- The lit suite exercises **Linux x86-64 and AArch64** (`%linux_x64_options`,
  `%linux_aarch64_options`).

(The exact set of shipped/validated target platforms is owned by the EpicTSAN runtime;
confirm against `Engine/Source/Runtime/Instrumentation/` before relying on a specific
target.)

---

## Building and Testing

EpicTSAN is built, tested, and deployed as part of the EpicClang toolchain — see
[Building the Compiler](EpicClang.md#building-the-compiler) in EpicClang.md for the
`build.go` workflow, the LLVM patch series, and the source/patch bidirectional-sync
rules. EpicTSAN adds `0004-EpicTSAN.patch` to that series.

The lit tests under `Engine/Source/Programs/EpicClang/Lit/EpicTSAN/` run with the rest
of the suite (`go run build.go test`):

| Test | Covers |
|------|--------|
| `BasicLoad.cpp` / `BasicStore.cpp` | Heap loads/stores instrumented; non-captured stack accesses skipped |
| `AtomicOps.cpp` | MSVC `std::atomic` member-call instrumentation |
| `MemTransfer.cpp` | `memcpy` / `memmove` / `memset` range instrumentation |
| `FuncEntryExit.cpp` | `__Instrument_FuncEntry` / `__Instrument_FuncExit` placement |
| `Disabled.cpp` | Functions opted out of instrumentation |
| `AutoRTFMInternal.cpp` | `__Instrument_*` marked `autortfm_mode_internal` under AutoRTFM |
