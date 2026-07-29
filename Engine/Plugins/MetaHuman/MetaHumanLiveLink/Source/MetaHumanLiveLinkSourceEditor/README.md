---
name: 'MetaHumanLiveLinkSourceEditor'
purpose: 'Editor details customization shared by MetaHuman Live Link subjects, providing the capture-neutrals UI on the common subject settings.'
status: 'production'
---

## Usage Notes

- The details customization is registered against the base `UMetaHumanLiveLinkSubjectSettings`, so it drives the panel for any derived MetaHuman subject that does not register its own class layout (e.g. the Live Link Face subject). This is why the capture-neutrals buttons appear on those subjects without their editor modules doing anything.
- A derived subject that registers its own class layout replaces this customization entirely (layouts do not chain), so such a customization must re-add any shared controls it still wants. Register the base layout last so derived registrations take precedence.
- The customization only builds when `bIsLiveProcessing` is true; the capture buttons are hidden for playback/Take Recorder subjects.

## Testing

- The module has no automated tests; it is Slate UI exercised manually through a live MetaHuman subject's details panel.

## Dependencies

- This is where editor-only UI for the shared subject settings belongs; keep it out of the runtime MetaHumanLiveLinkSource module so cooked/runtime targets do not pull in the property editor.

## Adding new code

- Adding editor UI shared across all MetaHuman subjects (new neutral/calibration controls)? Here, in the base subject-settings customization, so every derived subject that has no layout of its own inherits it.
- Adding UI for one source's own settings? No — that belongs in that source's editor module (LiveLinkFaceSourceEditor, MetaHumanLocalLiveLinkSourceEditor).
- Public vs private: public headers here are a deliberate extension surface for third parties building their own derived MetaHuman Live Link sources, so a customization stays public even without an in-tree consumer if third parties may need to subclass it; module wiring and property-type customizations stay in `Private/`.

## See also

- ../MetaHumanLiveLinkSource — the runtime subject settings customized here.
- ../LiveLinkFaceSourceEditor — sibling editor module; its face subject inherits this base customization.
- ../MetaHumanLocalLiveLinkSourceEditor — sibling editor module; registers its own subject customizations that override this base.
