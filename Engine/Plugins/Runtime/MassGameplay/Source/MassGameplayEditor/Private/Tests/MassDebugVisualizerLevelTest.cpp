// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCommonTypes.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_MASSGAMEPLAY_DEBUG && WITH_EDITORONLY_DATA

#include "EditorLevelUtils.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MassDebuggerSubsystem.h"
#include "MassDebugVisualizationComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

/**
 * Regression test for the mass debug visualizer being spawned into the world's current level.
 * The current level can be a streamed-in level owned by a different world (e.g. a level instance
 * being edited); a visualizer cached from such a level keeps the foreign world alive after the
 * level gets discarded.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassDebugVisualizerLevelTest, "System.Mass.Debug.VisualizerLevelPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMassDebugVisualizerLevelTest::RunTest(const FString& Parameters)
{
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	if (!TestNotNull(TEXT("Editor world"), World))
	{
		return false;
	}

	UMassDebuggerSubsystem* Debugger = World->GetSubsystem<UMassDebuggerSubsystem>();
	if (!TestNotNull(TEXT("MassDebuggerSubsystem on the editor world"), Debugger))
	{
		return false;
	}

	// Add a streamed sub-level and make it current. Its ULevel is outered to its own UWorld,
	// mirroring what level instance editing sets up.
	const FString SubLevelFilename = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Temp"), TEXT("MassDebugVisualizerLevelTest.umap"));
	FCreateNewStreamingLevelForWorldParams CreateParams(ULevelStreamingAlwaysLoaded::StaticClass(), SubLevelFilename);
	CreateParams.bUseSaveAs = false;
	ULevelStreaming* StreamingLevel = UEditorLevelUtils::CreateNewStreamingLevelForWorld(*World, CreateParams);
	if (!TestNotNull(TEXT("Streaming sub-level"), StreamingLevel))
	{
		return false;
	}

	// Once the sub-level is loaded there are no early returns: it must be removed and the current level
	// restored even on a failed run, or the polluted editor world bleeds into later tests in the session.
	ULevel* SubLevel = StreamingLevel->GetLoadedLevel();
	if (TestNotNull(TEXT("Loaded sub-level"), SubLevel))
	{
		UEditorLevelUtils::MakeLevelCurrent(StreamingLevel);
		TestEqual(TEXT("Sub-level is the current level"), World->GetCurrentLevel(), SubLevel);

		const TWeakObjectPtr<UWorld> SubLevelOuterWorld = SubLevel->GetTypedOuter<UWorld>();
		TestTrue(TEXT("Sub-level is owned by a different world"), SubLevelOuterWorld.IsValid() && SubLevelOuterWorld.Get() != World);

		UMassDebugVisualizationComponent* VisualizationComponent = Debugger->GetVisualizationComponent();
		if (TestNotNull(TEXT("Visualization component"), VisualizationComponent))
		{
			const AActor* Visualizer = VisualizationComponent->GetOwner();
			if (TestNotNull(TEXT("Visualizer actor"), Visualizer))
			{
				TestTrue(TEXT("Visualizer spawned in the persistent level"), Visualizer->GetLevel() == World->PersistentLevel);
			}
		}

		World->SetCurrentLevel(World->PersistentLevel);
		UEditorLevelUtils::RemoveLevelFromWorld(SubLevel);

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, /*bPerformFullPurge*/true);

		TestFalse(TEXT("Sub-level world got collected"), SubLevelOuterWorld.IsValid());
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_MASSGAMEPLAY_DEBUG && WITH_EDITORONLY_DATA
