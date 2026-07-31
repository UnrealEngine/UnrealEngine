---
name: 'CoreUObject'
purpose: 'Object layer of the engine: the UObject type system and the services expected by any code that defines or consumes uobjects.'
status: 'production'
---

## Purpose

CoreUObject provides the services of the UObject system itself - defining, constructing, reflecting, serializing,
loading, and garbage-collecting objects - sitting immediately above Core. That is the membership test: a service that
operates on objects without being part of what makes the object system work belongs in a module above.
The Verse VM is a resident subsystem here (`Public/VerseVM/`) - embedded deliberately for GC and UObject
interop; its conventions and guidance live in its own README.

## Usage Notes

- The cooker's dependency discovery and tracking rides on `TObjectPtr` access tracking in editor builds: declare
  UObject reference properties as `TObjectPtr`, not raw `UObject*`.
- `FObjectHandle`/`TObjectPtr` representation is build-dependent: editor builds use packed, late-resolved handles
  with access tracking; cooked games compile down to a raw `UObject*`; remote-object server targets substitute a
  remote handle. Write against the `TObjectPtr` API only - never assume the underlying representation. The mode
  matrix is in `Public/UObject/ObjectHandleDefines.h` and `ObjectHandle.h`.
- The two Verse gates differ: `WITH_VERSE_COMPILER` is on for editor and server targets; `WITH_VERSE_VM` is a
  per-target choice (`bUseVerseBPVM`). Code touching either must stay correct under all combinations.

## Testing

- Tests live in `Tests/` and by default compile only into low-level test targets (CoreUObject is covered by the
  FoundationTests runner). Write new tests against Catch2 directly via `TestHarness.h`, including any other Catch2
  headers after it; the `TestHarnessAdapter.h` shim and the older `IMPLEMENT_SIMPLE_AUTOMATION_TEST` tier inline in
  `Private/` are legacy - do not use them for new tests.
- GC reachability stress testing is a console-command harness (`gc.GenerateReachabilityStressData` /
  `gc.UnlinkReachabilityStressData`), not an automation test.

## Dependencies

- CoreUObject must stay immediately above Core: no dependencies on Engine-level or rendering modules. Any new
  dependency - public, private, or include-path-only - requires sign-off from the module owners, as does any new
  subsystem or significant change to an existing one.

## Adding new code

- Does it need Engine types, asset discovery, or editor tooling? Then it does not belong here - this module must
  stay loadable by every tool and server before those systems exist.
- Is it reflection-adjacent but usable without reflection (version GUIDs, `FName`, non-reflective pointer
  templates)? That surface lives in Core's `Public/UObject/`; the reflected implementation lives here.
- Is the surface for other engine modules but not games? Put it in `Internal/`, so it stays off the supported
  `Public/` surface that game code may depend on (`Internal/UObject/UObjectGlobalsInternal.h` states the convention).
- Does it hold GC-visible state? Prefer reflected properties (`UPROPERTY`/`TObjectPtr`) so the GC schema handles it.
  A hand-written `AddReferencedObjects` runs on GC worker threads during reference collection: it must be
  thread-safe, must not create or destroy objects or mutate the object graph, and must avoid contended locks.
  Expensive implementations must register via `UE::GC::RegisterSlowImplementation` (`Unbalanced`/`ExtraSlow`).
- Is it Verse VM code? It follows its own conventions - see `Public/VerseVM/README.md`.

## Deviations

- `bMinimizeGeneratedIncludes = true`. Reason: CoreUObject is UHT's own substrate; the full generated-header include
  set creates circular dependencies inside the module.
- `UnsafeTypeCastWarningLevel = Error`, stricter than the engine default. Reason: narrowing casts in reflection and
  serialization corrupt data for every module downstream.

## Performance Expectations

- GC reference traversal is the hottest path in the module: schema changes and `AddReferencedObjects`
  implementations are per-object, per-collection costs. No allocations or contended locks there.
- CoreRedirects lookups sit on every asset load and import path; new redirect query shapes need benchmarking at
  content scale before landing.

## See also

- `Public/VerseVM/README.md` - guidance for the resident Verse VM subsystem.
- `../Core/README.md` - the module below; owns the non-reflective `Public/UObject/` surface (version GUIDs, `FName`).
- `../AssetRegistry/README.md` - asset discovery and indexing built on top of this module.
- `Private/Serialization/Docs/AsyncLoading.md` - in-tree design doc for the package loader.
