---
name: MultiUserReplicationEditor
purpose: 'Editor-only asset definitions, Slate styling, and asset-editor toolkit for authoring Multi-User replication presets and stream configurations.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Usage Notes

- Editor-only module, loaded `PostDefault` so that `MultiUserClient` has finished initializing first. Do not shift the load phase earlier — asset definition registration and the editor toolkit both rely on `MultiUserClient` being ready.
- No public C++ API is intended for consumption. The module contributes asset types (`UMultiUserReplicationSessionPreset`, `UMultiUserReplicationClientPreset`, `UMultiUserReplicationStream`) and the editor UI to edit them; other code should reference the assets by path, not the C++ types.
- Asset definitions use the modern `FAssetDefinition` API, not the legacy `IAssetTypeActions` path. New asset types added here should follow suit.

## Dependencies

- Public: `ConcertClientSharedSlate`, `ConcertSharedSlate`, `ConcertSyncCore` — enough to define the assets and their Slate customizations without pulling MultiUserClient into public headers.
- Private: `UnrealEd`, `AssetRegistry`, `InputCore`, `Slate`, `ToolMenus`. No dependency on `MultiUserClient` in public or private headers — the coupling is intentionally through Concert core types, so replication presets outlive any given client implementation.

## Adding new code

- New replication preset / stream asset type? Add the `UObject` under `Internal/Assets/`, define the paired `FAssetDefinition` and factory in `Private/Assets/`.
- New editor UI for existing presets? `Private/StreamEditor/` — extend the toolkit rather than creating parallel editors.
- New editor style / icon? `Private/` under the `FMultiUserReplicationEditorStyle` set. Do not add styles to `MultiUserClient`; that module ships without editor loading anyway.
- Runtime replication behavior? Wrong module. This one owns authoring only; runtime lives in `MultiUserClient`.

## See also

- `../MultiUserClient/README.md` — the client that consumes the assets authored here.
- `../../../ConcertUI/ConcertSharedSlate/README.md`, `../../../ConcertUI/ConcertClientSharedSlate/README.md` — the widget foundation this module extends.
