---
name: MassMovementEditor
purpose: 'Editor-only property customization for FMassMovementStyleRef, presenting it as a dropdown of movement styles defined in UMassMovementSettings.'
status: experimental
status_remark: 'lives in the experimental MassGameplay plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Usage Notes

- The module has no callable public API. Its entire runtime effect is `StartupModule` registering the `IPropertyTypeCustomization` for `FMassMovementStyleRef` (defined in the sibling `MassMovement` module) and unregistering it on shutdown. Nothing should take a code dependency on it; it exists so any `FMassMovementStyleRef` property edits as a style picker instead of raw `Name`/`ID` fields.
- The dropdown reads `UMassMovementSettings::GetMovementStyles()`; selecting a style writes both the `Name` and `ID` child handles, with `ID` the authoritative key (`GetMovementStyleByID`) and `Name` kept only for displaying stale/invalid references. The "Create or Edit Movement Style..." entry deep-links to the Mass settings viewer. Child handles are looked up by literal field name, so renaming `FMassMovementStyleRef::Name`/`ID` breaks the customization.
- `Public/IMassMovementEditor.h` (`IMassMovementEditor`) is an empty placeholder `FAssetEditorToolkit` with no implementation - there is no asset editor here; do not build on it.

## Testing

No automation tests. The customization is exercised only by opening a details panel on a property of type `FMassMovementStyleRef` (e.g. `FMassMovementStyleParameters::Style`); changes need manual in-editor validation.

## Dependencies

- Editor-only; must not be referenced by any runtime module. It depends on `MassMovement` for the customized type and `UMassMovementSettings`. Keep runtime/simulation logic in `MassMovement`; this module holds only editor presentation.

## Adding new code

- Adding a customization for another MassMovement type? Register it next to the existing `RegisterCustomPropertyTypeLayout` call in `StartupModule` and unregister it symmetrically in `ShutdownModule`.
- Is the type or its data used at runtime? It does not belong here - it goes in `MassMovement`.
- Writing a property value generically across a struct handle? Reuse `UE::MassMovement::PropertyUtils::GetValue`/`SetValue` (`Public/MassMovementPropertyUtils.h`) rather than hand-rolling `AccessRawData`/transaction plumbing; they handle multi-selection and begin/end-transaction pairing.

## See also

- `../MassMovement/README.md` - owns `FMassMovementStyleRef`, `UMassMovementSettings`, and `FMassMovementStyle`; this module only customizes their editor display.
