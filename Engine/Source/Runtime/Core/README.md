---
name: 'Core'
purpose: 'Foundation layer of the engine: services that are expected to be used by most or all UE programs.'
status: 'production'
status_remark: 'under active modularization: parts of Core are being split into separate foundational modules'
---

## Purpose

Core provides the services that most or all UE programs are expected to need. That is the membership test: a service
only some programs would ever use belongs in a separate module, not here. The same test drives the ongoing
modularization - areas that can stand alone are progressively splitting into separate foundational modules. Being
universal is also why Core is the first thing every target links and the base of the shared PCH (`CoreSharedPCH.h`).
When an area needs more guidance, it gets its own README next to its headers.

## Usage Notes

- Include the specific headers you use; `Core.h` and `CoreMinimal.h` are umbrella headers kept for existing code,
  not for new code.
- Do not write code that assumes a particular `FMalloc` backend. Selection is per-platform and per-target
  (`FPlatformMemory::BaseAllocator()`) and overridable from the command line.

## Testing

- Tests live in `Tests/`, mirroring the `Public/` layout. By default they compile only into low-level test targets -
  for Core that is FoundationTests (`Engine/Source/Programs/LowLevelTests/FoundationTests`), which CI exercises
  across supported platforms.
- Write new tests against Catch2 directly via `TestHarness.h`, including any other Catch2 headers after it (UE
  redefines some Catch2 macros). The `TestHarnessAdapter.h` automation-framework shim used by existing tests is
  legacy; do not use it for new tests.
- The per-platform HAL backends in `Private/<Platform>/` have no cross-platform mock layer; they are only exercised
  when the suite runs on that platform.

## Dependencies

- Core is the root of the engine's module graph and must stay there: it links only self-contained low-level libraries
  and must never grow a dependency on a higher-level engine module. 
- The `PrivateIncludePathModuleNames` entries are interface-only by design and must not be converted into link
  dependencies.

## Adding new code

- Any new dependency - public, private, or include-path-only - requires sign-off from the Core owners, 
  as does any new subsystem or significant change to an existing one.
- Does it need reflection, `UObject`, or the property system? Then it belongs in CoreUObject. `Public/UObject/` here
  is strictly for what must exist below reflection: custom-version GUID registries, `FName` machinery, and
  non-reflective pointer templates and forward declarations.
- Is it platform-specific? Generic interface in `Public/GenericPlatform/`, per-platform implementation in that
  platform's own `Public/<Platform>/` and `Private/<Platform>/` directories, surfaced through the `FPlatform*` alias
  headers. This is still the pattern; there is no newer replacement.
- Can it be reached from inside an AutoRTFM transaction? Assume yes - Core is callable from transactional (Verse)
  code. Code that mutates shared or global state must either be transactionally safe or explicitly opt out via the
  `AutoRTFM` annotations and open APIs.
- Is it needed by other engine modules but not part of the public API? Put it in `Internal/`, so it stays off the
  supported `Public/` surface that any module, including game code, may depend on.
- New helpers over existing types go in the view- and range-based free-function surfaces (`UE::String` in
  `Public/String/`, `Algo/` for containers), not as new members on `FString`, `TArray`, and their siblings.

## Deviations

- `UnsafeTypeCastWarningLevel = Error` in `Core.Build.cs`, stricter than the engine default. Reason: an implicit
  narrowing in Core's containers, math, or serialization corrupts data for every module downstream.

## Performance Expectations

- The bottom layers - allocators, synchronization primitives, the task scheduler, the logging fast path - run
  under every workload in the engine; no heap allocation or lock acquisition may be added on those paths.

## See also

- `Public/Async/README.md` - rules for choosing and writing task-scheduling code.
- `../CoreUObject/README.md` - the reflection/UObject layer; counterpart to the `Public/UObject/` boundary described above.
- `../TraceLog` - the trace transport that Core's instrumentation (memory, callstack, platform events) emits into.
- `../ApplicationCore` - application, windowing, and input lifecycle, deliberately split from Core.
