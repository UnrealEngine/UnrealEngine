---
name: MassNavigationEditor
purpose: 'Editor-only debug actor for visually exercising ZoneGraph lane queries and Mass short-path generation in a level.'
status: experimental
status_remark: 'experimental MassAI plugin; mostly a stub - the module/asset-editor scaffolding is unimplemented'
---

## Status

Despite the name and `IMassNavigationEditor`/`FAssetEditorToolkit` scaffolding, there is no asset editor. `FMassNavigationEditorModule::StartupModule`/`ShutdownModule` load `PropertyEditor` but register no customization, toolkit, or menu; `IMassNavigationEditor` (in `Public/`) is an empty `FAssetEditorToolkit` subclass. The only working content is the debug testing actor below; treat the toolkit/customization scaffolding as not-yet-built, not a stable contract.

## Usage Notes

- The module's substance is `AMassNavigationTestingActor` (with `UMassNavigationTestingComponent`, both in `Private/`): drop it in a level near built ZoneGraph data to visualize `UZoneGraphSubsystem` nearest-lane queries and `FMassZoneGraphShortPathFragment` path generation. It re-runs on move (`PostEditMove`), property edits, and ZoneGraph rebuild/add/remove delegates. It is a developer aid, not runtime or shippable content.
- The preview deliberately generates up to five chained short paths from one cached lane, because the path buffer is smaller than the lane cache; this also exercises continuation of one short path into the next.
- All visualization is gated on `UE_ENABLE_DEBUG_DRAWING`; with debug drawing off the component still runs queries but draws nothing.

## Testing

No automation tests. The actor *is* the manual test harness for the navigation queries it wraps; correctness of the underlying navigation is covered (if anywhere) by the runtime navigation modules.

## Dependencies

- Editor-only; must not be referenced by runtime modules - runtime navigation lives in `MassNavigation`/`MassZoneGraphNavigation`. The `.Build.cs` dependency list (Slate, PropertyEditor, DetailCustomizations, AssetTools, ...) is far wider than the code uses, vestiges of the unbuilt asset-editor surface; do not treat an existing dependency as a supported pattern.

## Adding new code

- Adding ZoneGraph/Mass-navigation debug visualization or a query probe? Extend `UMassNavigationTestingComponent` and its `CreateDebugSceneProxy` under `Private/`, guarded by `UE_ENABLE_DEBUG_DRAWING`. Keep it editor-only.
- Adding runtime navigation behavior (processors, fragments, traits)? It belongs in `MassNavigation`/`MassZoneGraphNavigation`, not here.
- Building a real details customization or asset editor (the module's nominal purpose)? Register it in `StartupModule` and put the public surface in `Public/`; the existing `Public/` headers (the empty `IMassNavigationEditor` and the module header) are not a precedent for what to expose.

## See also

- `../MassZoneGraphNavigation` - runtime lane-following and the `FMassZoneGraphCachedLaneFragment`/`FMassZoneGraphShortPathFragment` types this tool visualizes.
- `../MassNavigation` - core Mass navigation runtime module.
