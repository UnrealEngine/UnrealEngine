---
name: MetaHumanSDKEditor
purpose: 'Editor-only tools for importing, exporting, and verifying MetaHuman assets and packages'
status: 'production'
---

## Purpose

This module is enabled by default and loads during the default plugin loading
phase. Its dependency chain is therefore paid by every editor session in every
project, whether or not MetaHumans are used. That constraint shapes the rules
below.

## Usage Notes

- Depend on this module for editor-side import, export, and verification of
  MetaHuman packages. Code that can run outside the editor belongs in
  `MetaHumanSDKRuntime`.
- Importing some asset types requires further plugins (for example, MetaHuman
  Characters require MetaHuman Creator). This module does not depend on or
  enable those plugins; import fails with an error directing the user to
  enable them.

## Testing

- Automation tests live in `Private/Tests/` and `Private/Cloud/Tests/` and run
  under the editor automation framework using small synthetic fixtures.
- End-to-end coverage with real MetaHuman assets is deliberately not in-tree —
  source assets exceed 1 GB. Validate changes to the import path with
  representative assets before submission.

## Dependencies

- Must not depend on `MetaHumanCreator`, directly or transitively. This module
  is default-loaded, so that dependency chain would be added to every project.
  Where an asset type needs MetaHuman Creator, the code detects its absence at
  runtime and reports an error instead of linking it.
- The public dependency list is deliberately minimal (`Core`, `Engine`,
  `MetaHumanSDKRuntime`). Extending it is a change for every consumer of this
  module; implementation-only dependencies belong in the private list.
- Cloud and authentication code must stay behind `Target.bCompileAgainstEditor`.

## Adding new code

This module and `MetaHumanSDKRuntime` are the default homes for generic
MetaHuman code.

- Is it generic MetaHuman functionality, rather than owned by one specific
  tool or asset type? If not, it belongs in the owning plugin.
- Does it avoid MetaHuman Creator and other large dependencies? If not, it
  belongs in a plugin that is not loaded by default.
- Does it need editor-only APIs? If yes, it lives here; if no, it goes in
  `MetaHumanSDKRuntime`.

APIs intended for third-party tooling go in `Public/`; `Private/` is
acceptable while an API is still under development.

## See also

- `MetaHumanSDKRuntime` — the non-editor half of this plugin; destination for
  anything that passes the first two questions but needs no editor code.
- `InterchangeDNA` — sibling editor module in this plugin, providing DNA
  import via Interchange.