# Toolsets left out of UE 5.9 (November)

This folder is `//UE6/Main/Engine/Plugins/Experimental/Toolsets@59938331` (MCP-6). The subfolders below are **not copied**
(`intake.py ue6-folder ... --exclude <name>`), and the 5.9 edition of `AllToolsets/AllToolsets.uplugin` does not list them
(a 5.9 generator script). Each needs an engine or feature-plugin API that 5.8 lacks and that costs more than
about an hour to bridge (PLAN.md 2.7; lead decisions 2026-10-31).
This file is 5.9-only.

| Toolset | Missing in 5.8 | Brings it back |
|---|---|---|
| CommonUIToolset | CommonUIDebugging module (new module of the CommonUI runtime plugin) and UE6 CommonUI deltas | MCP-9 |
| CaptureManagerToolset | UE6 CaptureManager modules (CaptureManagerEditorSettings, IngestBlueprint, TakeMetadata) | MCP-9 |
| MetaHumanToolsetCore | CaptureUtilsEditor / CaptureManagerCore (`CaptureProgressNotifier.h`) | MCP-9 |
| MetaHumanAnimatorToolset | MetaHuman plugins at UE6 API (MetaHumanToolsetCore and 14 MetaHuman modules) | MCP-9 |
| AllMetaHumanToolsets | aggregates the MetaHuman toolsets above | MCP-9 |
| MetaHumanGenerator | MetaHumanCharacter / MetaHumanSDK at UE6 API | MCP-9 |
| FabToolset | Fab plugin's UE6 catalog API (`FabCatalogTypes.h`); account-bound service | not planned |
| MassGameplayToolset | `Mass/Debugger.h`, the MassEntityConfigAsset editable-trait API | MCP-9 |
| CrashDiagnosticsToolset | the CrashDiagnostics known-issues API (`CrashKnownIssuesProvider.h`, FEditorCrashKnownIssuesColumn; 59851708, 23 files) on top of 35 CrashDiagnostics files that differ from 5.8 | MCP-9 |
| MutableAgentSkills | UCustomizableObjectScriptingSubsystem (59604629: a new 3,280-line Mutable editor subsystem); the plugin only holds skills that teach that API | MCP-9 |

Brought back with the Sequencer / Anim Mixer scripting backport from UE6/Main: the **native sequencer toolsets** that UE6
registers from engine scripting libraries, `SequencerScripting.MovieSceneBindingExtensions` and
`LevelSequenceEditor.LevelSequenceEditorSubsystem` (UE6 58995072). AnimationToolset's Python tests are registered again
(`init_unreal.py`), and `MovieSceneBindingExtensions.add_track` refuses an abstract or null class as a script error natively,
so the UE59_ADDTRACK_CLASS_CHECK stopgap is gone.

Known headless limitation (lead, 2026-10-31): AnimationAssistantToolset stays, but its Python test
`animation_toolset.tests.test_native_sequencer_binding_edits` is skipped under `-nullrhi` (opening a Level Sequence editor
there crashes in FLevelEditorSequencerIntegration::ActivateSequencerEditorMode in 5.9).

Kept from 5.8 (adapted to the UE6 registry by the mcp lane), not in `AllToolsets` until it links and passes its tests:
**MetaHumanGenerator** (Q-75).

Brought back after the November copy (listed in `AllToolsets`): **MVVMToolset** and **LiveCodingToolset** (UE6 versions, with the
MVVM editor-subsystem CLs and the Live Coding 1 parts of 57763952/58273391), **DataflowAgent** (UE6 version, with the Dataflow
scripting subsystem CLs), and **PCGToolset** (the 5.9 copy that was deleted, ported to the UE6 registry; UE6's version needs the PCG
Component Lite refactor).

UI toolsets brought back (listed in `AllToolsets`, UE-410110):
- **WidgetFinder**, with WidgetHelper, the SlateCore delegates it listens to (`SlateCoreDelegates.h`) and the Slate getters it
  reads. Matches the Fortnite version, except for its own `ToolsetManifestSeed.uasset`: not needed, since the shared seed in
  ToolsetRegistry covers `EnableCookedRuntimeSupport`. TEDS gained `ICoreProvider::GenerateDynamicColumnType`, a forwarder to
  `GenerateDynamicColumn`, so it builds unchanged.
- **SlateDebugger**, which replaces NavigationLoggerToolSet (converted to `USlateDebuggerSubsystem`).
- **WidgetStaticAnalysisToolset**, on top of the UMG editor subsystems now in 5.9 (`WidgetBlueprintEditorSubsystem.h`).

Tested on Release-5.9 @60058674 with `AllToolsets` enabled: SlateInspectorToolset, WidgetStaticAnalysisToolset, SlateDebugger,
UMGDebuggerSubsystem and the UMG WidgetBlueprint AI tools, 548/548 pass.

**NavMeshToolset** is at UE6 except two UE59 lines in NavMeshToolsetResolver.cpp: only the read-only accessors it calls
were backported (56381530), plus the invoker tile cap (59788203). Not taken, to keep new navigation behavior out of 5.9:
segment links (59576255; custom links are read with GetLinkData), the Frozen->Passive rename (55795088; PassiveCount is read
from FrozenCount) and SetRawInvokers / the Mass navigation trait (59595023; its ListNavInvokers test is not taken).

Removed by the copy: 5.8's SemanticSearchToolset (UE6 moved it to NotForLicensees), and UMGToolSet (UE6 deleted it).
UMGToolSet's tools now live in UMGEditor: `UWidgetBlueprintEditorSubsystem` and `UUMGDebuggerSubsystem`, which register their
own toolsets, so they need no `AllToolsets` entry.
