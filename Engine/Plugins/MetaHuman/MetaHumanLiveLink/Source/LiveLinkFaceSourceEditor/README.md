---
name: 'LiveLinkFaceSourceEditor'
purpose: 'Editor details customization and device-discovery UI for the Live Link Face source.'
status: 'production'
---

## Usage Notes

- The module has no public surface. It self-registers on startup (a details customization for `ULiveLinkFaceSourceSettings` and the "Live Link Face" project settings page) and does its job simply by being loaded in editor builds, so other modules should not take a dependency on it.
- Discovery runs only while a source's details panel is shown: each customization instance owns and `Start()`s its own `FLiveLinkFaceDiscovery` and `Stop()`s it on teardown. There is no shared, always-on discovery.
- The panel populates the address/port fields on single click and connects on double click (or via the Connect button); connection itself is delegated to `ULiveLinkFaceSourceSettings::RequestConnect()` in the runtime module.

## Testing

- The module has no automated tests; it is Slate UI exercised manually through the Live Link Face source's details panel.

## Dependencies

- This is where editor-only UI for the Live Link Face source belongs; keep it out of the runtime LiveLinkFaceSource module so cooked/runtime targets do not pull in Slate and the property editor.

## Adding new code

- Adding editor UI or validation for the source (new fields, error display)? Here, in the details customization.
- Adding a new setting or connection behaviour? No — settings live in `ULiveLinkFaceSourceSettings`/`ULiveLinkFaceSourceDefaults` and connection logic in `FLiveLinkFaceSource`, both in the runtime module; this module only presents them.
- Adding to `Public/`? The module has none by design and is consumed only through engine registration; new code stays private unless another editor module genuinely needs it.

## See also

- ../LiveLinkFaceSource — the runtime source and settings this module customizes.
- ../LiveLinkFaceDiscovery — device discovery surfaced by the panel.
