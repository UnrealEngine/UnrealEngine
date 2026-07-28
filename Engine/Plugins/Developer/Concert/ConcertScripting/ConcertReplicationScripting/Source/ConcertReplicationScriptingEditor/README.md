---
name: ConcertReplicationScriptingEditor
purpose: 'Editor-only property-grid customizations that render `FConcertPropertyChainWrapper` as a class-aware combobox for selecting replicatable properties.'
status: production
---

## Usage Notes

- `Type: Editor` in the plugin manifest; the module only loads in editor builds. No Blueprint / runtime consumers exist and none should be added.
- Customizations attach to `FConcertPropertyChainWrapper` (single) and its container variant via the `PropertyEditor` module; they cannot be moved to another struct without rewriting the runtime module's Blueprint surface.
- Recently used classes are cached in `FClassRememberer` so the combo does not reset between detail-panel sessions. That cache is per-process, not per-project — do not persist it to config.

## Dependencies

- Public: `PropertyEditor`, `Slate`, `SlateCore`. Private: `UnrealEd`, `ConcertSharedSlate`, `ConcertReplicationScripting`.
- Must not depend on `MultiUserClient` or `ConcertSyncClient`; this module extends the property editor for a Concert scripting struct, not for the Multi-User plugin.

## Adding new code

- New property-grid customization for another Concert scripting struct? `Private/Customization/`.
- New picker widget (list, chip, cascading combo)? `Private/Widgets/`; reuse `FClassRememberer` rather than duplicating the "recently used classes" behavior.
- Blueprint-facing or runtime behavior? Wrong module — that belongs in `ConcertReplicationScripting`; this module is editor-only.

## Deviations

- `ShortName = "CSE"` in `.Build.cs`. Reason: same Windows path-length constraint as the runtime sibling; the short name must stay.

## See also

- `../ConcertReplicationScripting/README.md` — the runtime module whose types this module customizes.
