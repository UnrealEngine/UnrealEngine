---
name: MassIrisReplicationEditor
purpose: 'Editor-only helper UObject backing the GetOptions-driven Details-panel dropdown that picks a Mass replication prioritizer profile for MassIrisReplication.'
status: experimental
status_remark: 'lives in the experimental MassIrisReplication plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Usage Notes

- The module's whole reason to exist is `UMassNetEditorHelpers::GetMassPrioritizerProfiles`, referenced by string from a runtime-module property in `MassNetTypes.h` via `meta=(GetOptions="MassIrisReplicationEditor.MassNetEditorHelpers.GetMassPrioritizerProfiles")`. That `GetOptions` path is a stringly-typed cross-module link: renaming the module, `UMassNetEditorHelpers`, or the function silently breaks the dropdown (the `FName` property falls back to a plain entry field) with no compile error. Keep all three names in sync with the meta string.
- The dropdown is populated by scanning `[/Script/IrisCore.NetObjectPrioritizerDefinitions]` for entries whose resolved `UNetObjectPrioritizerConfig` subclass carries the `MassEntityProfile` UCLASS meta tag. A project adds its own profile to the dropdown by tagging its config class, not by editing this module. The returned list always leads with `"None"` (meaning "leave the class-config default in place").
- `HasMetaData` is only available in editor builds, so the meta-tag filter is `#if WITH_EDITOR`; this is an editor module so the guard is belt-and-suspenders, but keep it if any code here is ever shared into a non-editor target.

## Testing

This module has no tests, and the `GetOptions` dropdown wiring is not automated. (The sibling `MassIrisReplicationTestSuite` covers the runtime schema/profile *builder* `FMassNetProfileBuilder`, which is unrelated to this module's prioritizer dropdown.)

## Dependencies

- Editor-only module; it must not be a dependency of the runtime `MassIrisReplication` module. The runtime side reaches it only through the `GetOptions` reflection string, which resolves to nothing in cooked/no-editor builds and degrades to a plain field - keep that coupling one-directional.
- Depends on `IrisCore` to resolve `UNetObjectPrioritizerConfig` for the meta-tag check, and on the runtime `MassIrisReplication` module for the configs it filters.

## Adding new code

- Adding another `GetOptions` provider or a property-type customization for a Mass-net type? Add a `static` `UFUNCTION()` returning `TArray<FString>` on `UMassNetEditorHelpers` (or a peer helper `UObject`), reference it by its full `Module.Class.Function` path from the runtime UPROPERTY meta, and keep it pure/side-effect-free (it runs on every dropdown populate).
- Does the code do editor-only work but feed a runtime property/asset? It belongs here. Does it define replication types, configs, or the profile data itself? That belongs in the runtime `MassIrisReplication` module - this module must never own runtime state.
- Reading reflection metadata? Guard it with `#if WITH_EDITOR`, matching the existing `MassEntityProfile` check.

## See also

- `../MassIrisReplication` - runtime sibling that declares the `MassEntityProfile`-tagged prioritizer configs and the property whose dropdown this module drives.
