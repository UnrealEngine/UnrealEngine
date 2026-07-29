---
name: 'MetaHumanLocalLiveLinkSource'
purpose: 'MetaHuman Live Link sources that generate facial animation from local video and audio media, running the solve in-process rather than receiving it from a networked device.'
status: 'production'
---

## Purpose

Provides the video and audio local sources and the abstract `FMetaHumanLocalLiveLinkSource` / `FMetaHumanLocalLiveLinkSubject` base they share. Unlike LiveLinkFaceSource, which streams animation already solved on a capture device, these sources read media samples locally and run the solver in-process.

## Usage Notes

- Each subject is an `FRunnable` that drives a MetaHuman processing pipeline (`UE::MetaHuman::Pipeline::FPipeline`) on its own thread: video subjects run the Hyprsense realtime mono solver, audio subjects the realtime speech-to-anim solver. Processing is expressed by assembling pipeline nodes, not by editing frame code inline.
- Subject settings derive from `UMetaHumanLiveLinkSubjectSettings`, so calibration, smoothing, head-pose handling and the capture-neutrals UI apply here exactly as for the networked face source.
- Media playback has a cross-platform UE-media path and a Windows-only Windows Media Foundation path; the WMF nodes are `#if PLATFORM_WINDOWS` and the WASAPI audio dependency is Windows-only.
- The source, subject, settings and monitor-widget base classes are public as a third-party extension surface for deriving new local sources; the concrete video/audio sources and their factories are private.

## Testing

- The module has no automated tests; it is exercised end-to-end by creating a source over sample media. Solve correctness lives with the solver nodes (Hyprsense realtime, realtime speech-to-anim), not here.

## Dependencies

- The facial/audio solve algorithms and media handling live in other modules (MetaHumanPipelineCore, MetaHumanCoreTech, SpeechAnimationSolver, and the engine media modules); this module only assembles them into per-subject pipelines and adapts the output to Live Link, so new solve or media work belongs in those modules.
- Editor-only dependencies (UnrealEd, PropertyEditor, EditorWidgets) are gated to editor targets; keep editor-only code behind that gate so the sources still build and run in non-editor targets.

## Adding new code

- Adding a processing step to a subject? Add a pipeline node and insert it into the subject's `FPipeline`, rather than processing frames inline in the `FRunnable`.
- Adding a new kind of local source (e.g. a new media backend)? Derive from `FMetaHumanLocalLiveLinkSource` / `FMetaHumanLocalLiveLinkSubject` with settings deriving from `UMetaHumanLocalLiveLinkSubjectSettings`; the base classes are public for exactly this.
- Adding a new solve algorithm? No — implement it as a node in the pipeline/solver modules and wrap it here.
- Public vs private: base source/subject/settings/monitor classes are the public third-party extension surface; concrete sources, factories and pipeline nodes stay in `Private/`.

## See also

- ../MetaHumanLiveLinkSource — shared subject-settings base and preprocessing these build on.
- ../MetaHumanLocalLiveLinkSourceEditor — editor UI (media source picker, subject monitor) for these sources.
- ../LiveLinkFaceSource — the networked counterpart, where the device performs the solve.
- Engine/Plugins/MetaHuman/MetaHumanCoreTechLib — MetaHumanPipelineCore solve nodes (Hyprsense realtime, realtime speech-to-anim).
