// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Scripting/EnvironmentQueryDebugTypes.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "EnvironmentQueryDebugSubsystem.generated.h"

class AEQSTestingPawn;

/**
 * EQS debugging tools for scripts: the EQS testing pawn's preview run and the EQS editor's Profiler.
 *
 * Every function is static. Both tools read EQS debug data, which Shipping and Test builds compile out; there every function raises.
 * The queries an AI ran last, which the Gameplay Debugger's EQS category shows, are read through GameplayDebuggerSubsystem
 * (SetDebugActor, SetCategoryEnabled "EQS", GetCategorySnapshots), not here.
 */
UCLASS(MinimalAPI)
class UEnvironmentQueryDebugSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Runs the testing pawn's query from the start, as selecting, moving or editing the pawn does: the previous run's steps are discarded and
	 * the pawn's default AI controller is spawned into its world when it has none.
	 * With TimeLimitPerStep not positive (the default) every generator and test runs and is recorded as one step before the call returns,
	 * unless one of them runs async: the call then returns after that step with the run in flight (the last step's Status is Processing).
	 * With a positive TimeLimitPerStep the call runs and records one time slice.
	 * A run in flight goes on only while the pawn ticks: a pawn spawned by script never does, a pawn loaded with its level only in a game
	 * world with Tick During Game set. Clearing QueryTemplate (set_editor_property) stops it and clears the preview, as it does in the editor.
	 * @param TestingPawn a testing pawn placed in a level, with a query template
	 */
	UFUNCTION(meta = (PythonCallable), Category = "AI|EQS")
	static ENVIRONMENTQUERYEDITOR_API void RunQueryPreview(AEQSTestingPawn* TestingPawn);

	/**
	 * The number of steps the pawn's last run recorded; 0 before any run, after one whose query could not be instanced, and after
	 * QueryTemplate was cleared.
	 * @param TestingPawn a testing pawn placed in a level
	 */
	UFUNCTION(meta = (PythonCallable), Category = "AI|EQS")
	static ENVIRONMENTQUERYEDITOR_API int32 GetQueryPreviewStepCount(AEQSTestingPawn* TestingPawn);

	/**
	 * One recorded step of the pawn's last run, with its items as the pawn's viewport draws them; discarded items are included whatever
	 * Draw Failed Items says. The pawn's StepToDebugDraw, the step its viewport shows, is not changed.
	 * @param TestingPawn a testing pawn placed in a level, with at least one recorded step
	 * @param StepIndex 0..GetQueryPreviewStepCount()-1, or -1 for the last recorded step
	 */
	UFUNCTION(meta = (PythonCallable), Category = "AI|EQS")
	static ENVIRONMENTQUERYEDITOR_API FEnvQueryPreviewStep GetQueryPreviewStep(AEQSTestingPawn* TestingPawn, int32 StepIndex = -1);

	/**
	 * The rows of the EQS editor's Profiler tab, worst time first; empty when nothing was recorded.
	 * Stats are process-wide. Every query the EQS manager runs to completion is recorded, in editor worlds too; the testing pawn's own runs are not.
	 * They are emptied whenever a world's EQS manager is created (PIE start, map load), not when PIE ends, so a fresh measurement is a fresh PIE session.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "AI|EQS")
	static ENVIRONMENTQUERYEDITOR_API TArray<FEnvQueryProfilerEntry> GetProfilerStats();

	/**
	 * One Profiler row with what "Show details for current query" overlays on the query's options and tests, and its tick load graph.
	 * The query need not be open. Stats are process-wide and are emptied whenever a world's EQS manager is created (PIE start, map load).
	 * @param QueryName a row name from GetProfilerStats
	 */
	UFUNCTION(meta = (PythonCallable), Category = "AI|EQS")
	static ENVIRONMENTQUERYEDITOR_API FEnvQueryProfilerDetails GetProfilerDetails(FName QueryName);

	/**
	 * Saves every recorded stat to a file, as the EQS editor's Save Stats does. An existing file at the path is replaced only by a completed save.
	 * Stats are process-wide and are emptied whenever a world's EQS manager is created (PIE start, map load).
	 * @param FilePath a .ue_eqs file in an existing directory
	 */
	UFUNCTION(meta = (PythonCallable), Category = "AI|EQS")
	static ENVIRONMENTQUERYEDITOR_API void SaveProfilerStats(const FString& FilePath);

	/**
	 * Replaces every recorded stat with the ones in a file, as the EQS editor's Load Stats does. An open Profiler tab refreshes only during PIE.
	 * The loaded stats are emptied, like recorded ones, whenever a world's EQS manager is created (PIE start, map load).
	 * @param FilePath a .ue_eqs file written by SaveProfilerStats, Save Stats or DumpEnvQueryStats
	 */
	UFUNCTION(meta = (PythonCallable), Category = "AI|EQS")
	static ENVIRONMENTQUERYEDITOR_API void LoadProfilerStats(const FString& FilePath);
};
