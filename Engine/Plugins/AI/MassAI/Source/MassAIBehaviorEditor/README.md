---
name: MassAIBehaviorEditor
purpose: 'Editor-only property customizations for the MassAIBehavior look-at priority types.'
status: experimental
status_remark: 'lives in the experimental MassAI plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Usage Notes

- This module is loaded for its side effects and has no public API or `Public/` headers. At `StartupModule` it registers `IPropertyTypeCustomization`s for the `MassLookAtPriority` and `MassLookAtPriorityInfo` structs (declared in `MassAIBehavior`) with the `PropertyEditor` module, unregistering them on shutdown. Nothing should take a code dependency on it.
- The two literal struct-name registrations and `FMassLookAtPriorityDetails`'s lookup of the private `Value` member by the literal child-property name `Value` (it cannot use `GET_MEMBER_NAME_CHECKED` on a private member) break silently with no compile error if those names change. The sibling `FMassLookAtPriorityInfoDetails` resolves its handles via `GET_MEMBER_NAME_CHECKED`, so renaming those members is a compile error instead.
- The priority dropdown reads from `UMassLookAtSettings` and subscribes to `UMassLookAtSettings::OnMassLookAtPrioritiesChanged`, so it reflects settings edits live; its labels are settings-driven, not enum-driven.

## Testing

No automation tests. This is Slate property-grid UI, verified by inspecting the panels for the look-at priority types in the editor.

## Dependencies

- Editor-only; must never be a dependency of a runtime/cooked module. All dependencies are private. It reaches into `MassAIBehavior` for the customized struct types and `UMassLookAtSettings`; the `Settings` module is a `PrivateIncludePathModuleName` only (for the settings-viewer redirect), not linked.

## Adding new code

- Adding a customization for another MassAIBehavior type? Add the `IPropertyTypeCustomization` under `Private/` and register/unregister it symmetrically in `FMassAIBehaviorEditorModule::StartupModule`/`ShutdownModule`.
- Is the type or logic needed at runtime (cooked game)? It does not belong here - put it in `MassAIBehavior`. This module is strictly editor presentation and must not exist in a packaged build.
- There is intentionally no `Public/` surface; introducing one signals the module has outgrown its single purpose.

## See also

- `../MassAIBehavior/README.md` - runtime module owning `FMassLookAtPriority`, `FMassLookAtPriorityInfo`, and `UMassLookAtSettings`, the types this module customizes.
