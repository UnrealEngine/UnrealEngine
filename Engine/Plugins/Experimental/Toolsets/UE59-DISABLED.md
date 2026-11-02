# Toolsets left out of UE 5.9 (November)

This folder is `//UE6/Main/Engine/Plugins/Experimental/Toolsets@59938331` (MCP-6). The subfolders below are **not copied**
(`intake.py ue6-folder ... --exclude <name>`), and the 5.9 edition of `AllToolsets/AllToolsets.uplugin` does not list them
(`_UE59/tools/toolsets/alltoolsets_59.py`). Each needs an engine or feature-plugin API that 5.8 lacks and that costs more than
about an hour to bridge (PLAN.md 2.7; lead decisions 2026-10-31). Evidence: `_UE59/Docs/Validation/tools/scan/`.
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
| PCGToolset | `PCGEditorSubsystem.h`, `PCGEditorScriptingTypes.h` (UE6 PCG editor scripting) | MCP-9 |
| MassGameplayToolset | `Mass/Debugger.h`, the MassEntityConfigAsset editable-trait API | MCP-9 |
| DataflowAgent | `Dataflow/DataflowScriptingSubsystem.h` and its types (UE6 Dataflow scripting) | MCP-9 |
| WidgetStaticAnalysisToolset | `WidgetBlueprintEditorSubsystem.h`, `Blueprint/UserWidgetVariantResolver.h` (UE6 UMG) | MCP-9 |
| MVVMToolset | UMVVMEditorSubsystem design-time preview (58997179, with runtime MVVMView changes), TryAutoConvertBinding conversion (58936748), SetEventArgumentLiteral (59382090), UMVVMBlueprintView::RecreateGeneratedGraphs (55100761). A shim that compiles out those 4 tools is possible. | MCP-9 |
| CrashDiagnosticsToolset | the CrashDiagnostics known-issues API (`CrashKnownIssuesProvider.h`, FEditorCrashKnownIssuesColumn; 59851708, 23 files) on top of 35 CrashDiagnostics files that differ from 5.8 | MCP-9 |
| LiveCodingToolset | ILiveCodingModule::GetOnCompileFinishedDelegate / IsReadyForReload (58273391): its LiveCoding module changes conflict with 5.8's Live++ 2 module (about 300 lines of drift) | MCP-9 |
| MutableAgentSkills | UCustomizableObjectScriptingSubsystem (59604629: a new 3,280-line Mutable editor subsystem); the plugin only holds skills that teach that API | MCP-9 |

Not in 5.9 (lead, 2026-10-31; MCP-9 brings them back): the **native sequencer toolsets** that UE6 registers from engine
scripting libraries, `SequencerScripting.MovieSceneBindingExtensions` and `LevelSequenceEditor.LevelSequenceEditorSubsystem`
(UE6 58995072, 167 files). 5.9 does not register them, so ToolsetRegistry and MCP cannot call them; AnimationAssistantToolset's
skills that name them get a "toolset not registered" error. AnimationToolset's Python tests (which exercise them) are not
registered in 5.9 (`init_unreal.py`), so they are out of the gate. Python's `MovieSceneBindingExtensions.add_track` with an
abstract or null class is refused as a script error (UE59_ADDTRACK_CLASS_CHECK) instead of 5.8's fatal NewObject.

Known headless limitation (lead, 2026-10-31): AnimationAssistantToolset stays, but its Python test
`animation_toolset.tests.test_native_sequencer_binding_edits` is skipped under `-nullrhi` (opening a Level Sequence editor
there crashes in FLevelEditorSequencerIntegration::ActivateSequencerEditorMode in 5.9).

Kept from 5.8 (adapted to the UE6 registry by the mcp lane), not in `AllToolsets` until they link and pass their tests:
**DataflowAgent**, **MetaHumanGenerator**, **UMGToolSet** (Q-75). 5.8's MVVMToolset was deleted (lead, 2026-10-31).

Not in `AllToolsets` yet: **WidgetFinder** and **SlateDebugger** (UI plugins that UE6's AllToolsets lists; MCP-22).

Copied with compat (not disabled): **NavMeshToolset**. The adaptive-navmesh tools are compiled out under `UE59_COMPAT`;
see `NavMeshToolset/README.md`. A real backport is a Should item after m3.

Removed by the copy: 5.8's SemanticSearchToolset (UE6 moved it to NotForLicensees). UMGToolSet stays only if it builds
against the UE6 registry within about an hour (Q-75).
