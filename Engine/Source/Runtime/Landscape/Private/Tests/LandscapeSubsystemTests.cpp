// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "Landscape.h"
#include "LandscapeSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/WeakObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * A landscape spawned at runtime has no landscape guid. It still registers with ULandscapeSubsystem, so removing its level from the world
 * must unregister it like any other landscape, rather than leaving it in the subsystem's actor list (which the level removal cleanup
 * then asserts on, and which keeps the actor alive after its level is gone).
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLandscapeSubsystemInvalidGuidLandscapeLevelRemovalTest,
	"Landscape.Subsystem.InvalidGuidLandscapeIsUnregisteredOnLevelRemoval",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLandscapeSubsystemInvalidGuidLandscapeLevelRemovalTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld = */false);
	UTEST_NOT_NULL("Game world", World);

	FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
	WorldContext.SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());

	ON_SCOPE_EXIT
	{
		World->DestroyWorld(/*bInformEngineOfWorld = */false);
		GEngine->DestroyWorldContext(World);
	};

	ULandscapeSubsystem* LandscapeSubsystem = World->GetSubsystem<ULandscapeSubsystem>();
	UTEST_NOT_NULL("Landscape subsystem", LandscapeSubsystem);

	bool bLoadSucceeded = false;
	ULevelStreamingDynamic* LevelStreaming = ULevelStreamingDynamic::LoadLevelInstance(World, TEXT("/Engine/Maps/Templates/Template_Default"),
		FVector::ZeroVector, FRotator::ZeroRotator, bLoadSucceeded);
	UTEST_TRUE("Level instance load requested", bLoadSucceeded);
	UTEST_NOT_NULL("Level instance streaming object", LevelStreaming);

	World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
	ULevel* StreamedLevel = LevelStreaming->GetLoadedLevel();
	UTEST_NOT_NULL("Level instance loaded", StreamedLevel);
	UTEST_TRUE("Level instance added to world", StreamedLevel->bIsVisible);

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.OverrideLevel = StreamedLevel;
	ALandscape* Landscape = World->SpawnActor<ALandscape>(SpawnParameters);
	UTEST_NOT_NULL("Landscape spawned in the level instance", Landscape);
	UTEST_FALSE("Runtime-spawned landscape has no landscape guid", Landscape->GetLandscapeGuid().IsValid());
	UTEST_TRUE("Landscape registered with the landscape subsystem", Landscape->bIsRegisteredWithSubsystem);
	UTEST_EQUAL("Landscape registered with this world's landscape subsystem", Landscape->RegisteredToSubsystem.Get(), LandscapeSubsystem);
	const TWeakObjectPtr<ALandscape> WeakLandscape(Landscape);

	LevelStreaming->SetShouldBeLoaded(false);
	LevelStreaming->SetShouldBeVisible(false);
	LevelStreaming->SetIsRequestingUnloadAndRemoval(true);
	World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
	UTEST_NULL("Level instance removed from world and unloaded", LevelStreaming->GetLoadedLevel());

	// The actor normally survives until the next garbage collection, so only check its registration when it is still around
	if (ALandscape* RemovedLandscape = WeakLandscape.Get())
	{
		UTEST_FALSE("Landscape still registered with the landscape subsystem once its level was removed", RemovedLandscape->bIsRegisteredWithSubsystem);
		UTEST_NULL("Landscape still points at the landscape subsystem once its level was removed", RemovedLandscape->RegisteredToSubsystem.Get());
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
