---
name: 'MetaHumanLocalLiveLinkSourceEditor'
purpose: 'Editor details customizations and media-source picker UI for the local (video/audio) MetaHuman Live Link sources.'
status: 'production'
---

## Usage Notes

- Loaded as an editor module with no public surface: it self-registers details customizations for the local source and subject settings classes and a "MetaHuman Live Link (Video)" project settings page, so other modules should not depend on it.
- These subject customizations replace the shared base customization from MetaHumanLiveLinkSourceEditor (details layouts do not chain), so any capture-neutrals or other shared controls that should still appear must be re-added here. Register base classes last so these derived layouts take precedence.
- The media-source picker (media file and track selection) is built by `FMetaHumanMediaSourceCustomization` and shared by the video and audio source customizations, parameterised by its `bIsVideo` argument.

## Testing

- The module has no automated tests; it is Slate/details UI exercised manually when adding a local source.

## Dependencies

- This is where editor-only UI for the local sources belongs; keep it out of the runtime MetaHumanLocalLiveLinkSource module so cooked/runtime targets do not pull in the property editor.

## Adding new code

- Adding editor UI for a local source or subject? Here — add or extend the matching details customization and register it in the module's `StartupModule`.
- Adding a control shared across all MetaHuman subjects (not just local)? No — that belongs on the base subject-settings customization in MetaHumanLiveLinkSourceEditor; note a local customization registered here overrides it for local subjects.
- Public vs private: this module has no public surface and is consumed only through property-editor registration, so new code stays in `Private/`.

## See also

- ../MetaHumanLocalLiveLinkSource — the runtime sources and subjects these customizations edit.
- ../MetaHumanLiveLinkSourceEditor — base subject-settings customization these override, and the shared editor style.
