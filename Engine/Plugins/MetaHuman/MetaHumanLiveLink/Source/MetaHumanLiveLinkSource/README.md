---
name: 'MetaHumanLiveLinkSource'
purpose: 'Shared runtime base for MetaHuman Live Link sources: the common subject settings plus per-frame calibration, smoothing and head-pose processing.'
status: 'production'
---

## Usage Notes

- This is the shared base for every MetaHuman Live Link source (e.g. LiveLinkFaceSource, MetaHumanLocalLiveLinkSource). Source-specific settings should derive from `UMetaHumanLiveLinkSubjectSettings` and call its `PreProcess` per frame rather than reimplementing calibration, smoothing, or head-pose handling.
- `PreProcess` mutates the frame in place and expects each frame to already carry the head-pose property values and a `HeadPoseMode` metadata entry; producing those is the derived source's responsibility, and a frame missing them trips an ensure and is dropped.
- Calibration, smoothing and head-pose are all applied inline through the subject settings' `PreProcess`; that integrated path is what the sources use. `UMetaHumanSmoothingPreProcessor` is a standalone `ULiveLinkFramePreProcessor` that is not currently wired into any source and should not be assumed to run.
- Controls are gated on `bIsLiveProcessing`; a source producing live data must set it (playback/Take Recorder subjects leave it false so live-only controls stay hidden).

## Testing

- The module has no automated tests. Calibration/smoothing correctness lives with those algorithms in MetaHumanCoreTech; this layer is exercised end-to-end through the derived sources.

## Dependencies

- Calibration and smoothing algorithms — and the default smoothing asset loaded from `/MetaHumanCoreTech/RealtimeMono/DefaultSmoothing` — come from MetaHumanCoreTech. They live there, not here, because MetaHuman performance processing shares them; this module is only the Live Link integration layer, so new algorithm work belongs in MetaHumanCoreTech and is surfaced here.
- Public types extend LiveLink base classes, hence the public LiveLink dependency; source transports (sockets, capture protocol) must not leak in here — they belong in the concrete source modules.

## Adding new code

- Adding per-frame processing shared across MetaHuman sources? Here — extend `UMetaHumanLiveLinkSubjectSettings::PreProcess`, the integrated path the sources actually run.
- Adding a new calibration or smoothing algorithm? No — implement it in MetaHumanCoreTech and expose the parameters/asset here.
- Adding source- or device-specific settings? No — put those on the derived settings class in the specific source module and keep this base source-agnostic.
- Public vs private: public headers are a deliberate extension surface consumed by sibling source and editor modules and by third parties building their own derived sources, so they stay public even without an in-tree consumer; anything not intended for such reuse stays in `Private/`.

## See also

- ../LiveLinkFaceSource — derived source (network face capture) built on this base.
- ../MetaHumanLocalLiveLinkSource — derived source (local media playback) built on this base.
- ../MetaHumanLiveLinkSourceEditor — editor customizations for the settings and preprocessor defined here.
- Engine/Plugins/MetaHuman/MetaHumanCoreTechLib — calibration/smoothing algorithms and default assets.
