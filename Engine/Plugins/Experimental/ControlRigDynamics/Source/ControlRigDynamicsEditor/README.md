---
name: ControlRigDynamicsEditor
purpose: 'Editor tooling for ControlRigDynamics: a debug tab and toolbar button in the Control Rig editor, plus the CVar bindings behind them'
status: experimental
---

## Status

Editor-only companion to the `ControlRigDynamics` runtime module. It adds the UI used to inspect and tune
a running dynamics simulation from inside the Control Rig editor. It ships no gameplay code. It is never
cooked into a runtime target. It has no `Public/` folder, and exports no symbols.

## Usage Notes

- `FControlRigDynamicsEditorModule` registers a "ControlRigDynamicsDebug" nomad tab and a "Dynamics Debug"
  toolbar button in the Control Rig editor. When the sibling `ControlRigPhysicsEditor` module is present,
  the tab docks next to that plugin's debug tab.
- The module supplies a custom `SetReuseTabMethod`, and tracks the live tab in a weak pointer. Reason:
  `FindExistingLiveTab` uses strict `FTabId` equality, so it cannot find the tab once a user relocates it.
  The default reuse path would then spawn a duplicate.
- `SControlRigDynamicsDebugWidget` is an override/value grid that drives the `ControlRig.Dynamics.*` CVars.
- `ControlRigDynamicsCVarBindings` wraps each CVar, so the widget reads and writes it without a direct
  reference to the CVar object. The runtime module defines the CVars themselves. There are several binding
  shapes. Each uses a sentinel the widget must round-trip:
  - `FCVarSimpleToggleBinding`: plain 0/1, no override column.
  - `FCVarOverrideToggleBinding`: tri-state (`-1` = use the asset value, `0` = force off, `1` = force on),
    with an Apply checkbox in the override column.
  - `FCVarOverrideNumericBinding`: a negative value means the override is inactive.
  - `FCVarEnumDropdownBinding`: an empty string means the override is inactive. Any other value is an enum
    value name.
- The bindings live in a `ControlRigDynamicsEditor` namespace, so their symbols do not collide with the
  similarly named bindings in `ControlRigPhysicsEditor` when both editor modules link into one target.

## Testing

- No automated tests. To verify, open a Control Rig asset that uses the dynamics nodes. Open the "Dynamics
  Debug" tab. Confirm the CVar cells drive the running simulation.

## Adding new code

- Exposing a new runtime CVar in the widget? Add its wrapper to `ControlRigDynamicsCVarBindings`. Do not
  use the CVar object in the widget directly. Pick the binding shape that matches the CVar's sentinel
  convention, and keep that convention.
- Adding UI? It stays in `Private/`. Do not add a `Public/` folder or export symbols. If another module
  needs the functionality, the code belongs in the runtime module.

## See also

- `../ControlRigDynamics/README.md`: runtime module that defines the CVars and simulation this debugs.
- `../../ControlRigPhysics/Source/ControlRigPhysicsEditor/README.md`: sibling editor module with the same
  CVar-bindings pattern. This one docks its debug tab beside that module's tab.
