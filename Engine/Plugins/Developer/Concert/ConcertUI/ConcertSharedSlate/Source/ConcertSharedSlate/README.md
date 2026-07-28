---
name: ConcertSharedSlate
purpose: 'Client-runtime-free Slate foundation for Concert UIs: session browser, activity log, replication view / stream / column abstractions, and shared styling.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Usage Notes

- Consumers include the standalone Multi-User server UI (`MultiUserServer`), recovery tools, and the crash-report editor client — anywhere that needs Concert widgets *without* dragging in `ConcertSyncClient` or `UnrealEd`. Everything here must remain buildable in that shape.
- The replication data / view / column contracts (`IReplicationStreamModel`, `IEditableReplicationStreamModel`, `IReplicationTreeColumn`, `IPropertyTreeView`, `IStreamExtender`) are abstract. Concrete client-side implementations that need actor selection or an editor world live in `ConcertClientSharedSlate` — do not implement them here.
- Slate is game-thread only; no widget or model here is thread-safe. That is the codebase norm and is not repeated inside individual files.

## Dependencies

- Public: `Core`, `CoreUObject`, `Slate`, `Concert`, `ConcertSyncCore`, `UndoHistory`.
- **Must not** depend on `ConcertClient`, `ConcertSyncClient`, `UnrealEd`, `LevelEditor`, or any editor selection / world module. That prohibition is the reason this module exists as a separate library from `ConcertClientSharedSlate`; violating it breaks the server and recovery-tool builds.

## Adding new code

- Widget or model that only needs Concert core types (session, activity, message-shaped data)? Belongs here.
- Widget that needs `GWorld`, editor selection, an actor iterator, or the sync client? Wrong module — put it in `ConcertClientSharedSlate`.
- Styling / icon / color set? `ConcertFrontendStyle` alongside the existing entries.
- New replication tree column? Implement `IReplicationTreeColumn`; keep the concrete data source pluggable so the same column works for server-side and client-side callers.

## See also

- `../../ConcertClientSharedSlate/README.md` — the client-only extension layer that adds editor-world-aware sources and customizations on top of these abstractions.
- `../../../ConcertMain/Source/Concert/README.md`, `../../../ConcertSync/ConcertSyncCore/README.md` — the data types these widgets render.
