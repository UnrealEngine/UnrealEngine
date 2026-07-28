---
name: ConcertReplicationScripting
purpose: 'Blueprint-facing queries for Concert replication property metadata: enumerate, filter, and inspect replicatable property chains on a class.'
status: production
---

## Usage Notes

- Runtime module (`Type: Runtime`); safe to link into packaged builds and works without an editor. There is no `WITH_CONCERT` gating in this module — the property-chain concepts it exposes are Concert-independent.
- Scope is *metadata*, not *session control*. This module answers "what properties on `UClass X` are replicable through Concert?"; it does not join sessions, take authority, or transmit data. For session/scripting APIs use `MultiUserClientLibrary`.
- The public entry point is `UConcertReplicationBlueprintFunctionLibrary`. Queries are stateless and re-scan the class on each call, so avoid calling them in performance-sensitive paths.
- The Blueprint-visible property-chain wrapper (`FConcertPropertyChainWrapper`) is the only type this module exposes to Blueprint. Do not surface Concert C++ types through Blueprint from this module.

## Dependencies

- Public: `Core`, `CoreUObject`, `Engine`, `ConcertSyncCore` (for `FConcertPropertyChain` and friends). Private: `ConcertTransport` (logging only).
- Must not depend on `MultiUserClient`, `ConcertSyncClient`, or any editor module.

## Adding new code

- Blueprint-callable query over replication property metadata? Add to `UConcertReplicationBlueprintFunctionLibrary` as a `UFUNCTION(BlueprintPure)`; there is no need for a second UObject.
- New property-chain predicate shape? Extend `FPropertyChainPredicate` and add the paired Blueprint helper.
- Editor-only customization (details panel, combo picker)? Wrong module — put it in `ConcertReplicationScriptingEditor`.
- Session / authority / event scripting? Wrong module — `MultiUserClientLibrary` owns that surface.

## Deviations

- `ShortName = "CS"` in `.Build.cs`. Reason: the plugin path is deep enough that the default UBT-generated intermediate path exceeds the Windows path limit; the short name must stay.

## See also

- `../ConcertReplicationScriptingEditor/README.md` — the editor sibling that provides property-grid customizations for `FConcertPropertyChainWrapper`.
- `../../../ConcertSync/ConcertSyncCore/README.md` — owns the underlying `FConcertPropertyChain` types this module wraps.
- `../../../ConcertApp/MultiUserClient/Source/MultiUserClientLibrary/README.md` — sibling Blueprint layer for session-scoped Multi-User APIs; consumes types from this module, does not overlap with it.
