---
name: ConcertClientSharedSlate
purpose: 'Editor-client bindings for the abstract widgets in `ConcertSharedSlate`: actor/property sources tied to `GWorld` and editor selection, replication-to-transaction translation, and per-class matching rules.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Usage Notes

- Requires an editor context: `GWorld`, editor selection, `UnrealEd`, and a live `ConcertSyncClient` must all be present. Do not attempt to use this module in the standalone server or recovery tools — `ConcertSharedSlate` is the intended dependency there.
- Object / property sources here (`WorldActorSource`, `SelectedActorsSource`, `SelectPropertyFromUClassModel`, `ReplicatablePropertySource`, ...) plug into the abstract interfaces declared in `ConcertSharedSlate`. Callers should hold the interface pointer, not the concrete type.
- Replication-into-editor translation (`ModifyObjectInLevelHandler`) turns incoming property changes into editor transactions. New replication surfaces that need undo support should route through this handler rather than mutating properties raw.
- Per-class / per-subobject matching rules (`ConcertStreamObjectAutoBindingRules`, `ConcertPerClassSubobjectMatchingRules`, `ConcertInheritableClassOption`) are the authoritative extension points for controlling what auto-binds; hard-coding class allow/deny lists is the wrong approach.

## Dependencies

- Public: `Engine`, `EditorStyle`, `SlateCore`, `ConcertSyncClient`, plus the base `ConcertSharedSlate`.
- Private: `UnrealEd`, `AssetRegistry`, `EditorWidgets`, `EditorFramework`, `InputCore`, `ConcertClient`, `ToolMenus`.
- The dep list is what enforces the "editor-only" nature of the module. If a new file needs to compile without `UnrealEd`, it belongs in `ConcertSharedSlate` instead.

## Adding new code

- Actor / property source that reads editor state? Belongs here; implement the source interface from `ConcertSharedSlate`.
- Object-modification handler that must integrate with the editor undo stack? Here — extend `ModifyObjectInLevelHandler` or add a sibling.
- Widget or model that doesn't need editor state? Wrong module — put it in `ConcertSharedSlate`.
- Client-widget factory overrides (custom row appearance, custom detail row)? `ClientReplicationWidgetFactories` / `ClientReplicationWidgetDelegates` — the pluggable-appearance surface exists for this.

## See also

- `../../ConcertSharedSlate/README.md` — the abstract widget / model surface this module implements against.
- `../../../ConcertSync/ConcertSyncClient/README.md` — the sync-client runtime this module needs to make its sources meaningful.
- `../../../ConcertApp/MultiUserClient/README.md` — the primary consumer (editor Multi-User UI).
