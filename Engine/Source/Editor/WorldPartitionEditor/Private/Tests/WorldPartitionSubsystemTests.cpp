// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "WorldPartition/HLOD/HLODActor.h"
#include "WorldPartition/WorldPartitionRuntimeSpatialHash.h"
#include "WorldPartition/WorldPartitionSubsystem.h"

#define TEST_NAME_ROOT "System.Engine.WorldPartition.Subsystem"

namespace WorldPartitionSubsystemTests
{
	const FName MainPartitionName("MainPartition");
	const FName MissingName("Missing");

	UWorld* NewMap(bool bIsPartitioned)
	{
		TGuardValue<bool> UnattendedScriptGuard(GIsRunningUnattendedScript, true);
		return GEditor->NewMap(bIsPartitioned);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldPartitionSubsystemChangesToUnpartitionedWorldTest, TEST_NAME_ROOT ".ChangesToUnpartitionedWorldReturnFalse", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWorldPartitionSubsystemChangesToUnpartitionedWorldTest::RunTest(const FString& Parameters)
{
	UWorld* World = WorldPartitionSubsystemTests::NewMap(/*bIsPartitioned=*/false);
	UWorldPartitionSubsystem* WorldPartitionSubsystem = UWorld::GetSubsystem<UWorldPartitionSubsystem>(World);
	if (!TestNotNull(TEXT("World Partition subsystem of a new blank map"), WorldPartitionSubsystem))
	{
		return false;
	}

	// Each refusal is also reported to the calling script, which is the only thing a Python caller sees
	AddExpectedError(TEXT("is not partitioned"), EAutomationExpectedErrorFlags::Contains, 9);
	TestFalse(TEXT("SetStreamingEnabled succeeded"), WorldPartitionSubsystem->SetStreamingEnabled(true));
	TestFalse(TEXT("SetRuntimeHashClass succeeded"), WorldPartitionSubsystem->SetRuntimeHashClass(UWorldPartitionRuntimeSpatialHash::StaticClass()));
	TestFalse(TEXT("RemoveRuntimePartition succeeded"), WorldPartitionSubsystem->RemoveRuntimePartition(WorldPartitionSubsystemTests::MainPartitionName));
	TestFalse(TEXT("RenameRuntimePartition succeeded"), WorldPartitionSubsystem->RenameRuntimePartition(WorldPartitionSubsystemTests::MainPartitionName, FName("Renamed")));
	TestFalse(TEXT("AddHLODSetup succeeded"), WorldPartitionSubsystem->AddHLODSetup(WorldPartitionSubsystemTests::MainPartitionName, FName("HLOD_Test")));
	TestFalse(TEXT("RemoveHLODSetup succeeded"), WorldPartitionSubsystem->RemoveHLODSetup(WorldPartitionSubsystemTests::MainPartitionName, FName("HLOD_Test")));
	TestFalse(TEXT("SetHLODSetupLayers succeeded"), WorldPartitionSubsystem->SetHLODSetupLayers(WorldPartitionSubsystemTests::MainPartitionName, FName("HLOD_Test"), TArray<UHLODLayer*>()));
	TestFalse(TEXT("BuildHLODs succeeded"), UWorldPartitionSubsystem::BuildHLODs(World));
	TestFalse(TEXT("DeleteHLODs succeeded"), UWorldPartitionSubsystem::DeleteHLODs(World));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldPartitionSubsystemRefusedChangesTest, TEST_NAME_ROOT ".RefusedChangesToPartitionedWorldReturnFalse", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWorldPartitionSubsystemRefusedChangesTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT
	{
		WorldPartitionSubsystemTests::NewMap(/*bIsPartitioned=*/false);
	};

	UWorld* World = WorldPartitionSubsystemTests::NewMap(/*bIsPartitioned=*/true);
	UWorldPartitionSubsystem* WorldPartitionSubsystem = UWorld::GetSubsystem<UWorldPartitionSubsystem>(World);
	if (!TestNotNull(TEXT("World Partition subsystem of a new partitioned map"), WorldPartitionSubsystem))
	{
		return false;
	}

	const TArray<FName> HLODSetupNames = WorldPartitionSubsystem->GetHLODSetupNames(WorldPartitionSubsystemTests::MainPartitionName);
	if (!TestFalse(TEXT("A new partitioned map has HLOD setups"), HLODSetupNames.IsEmpty()))
	{
		return false;
	}

	AddExpectedError(TEXT("must be a non-abstract WorldPartitionRuntimeHash class"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("SetRuntimeHashClass without a class succeeded"), WorldPartitionSubsystem->SetRuntimeHashClass(nullptr));

	AddExpectedError(TEXT("is the last runtime partition"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("RemoveRuntimePartition of the last runtime partition succeeded"), WorldPartitionSubsystem->RemoveRuntimePartition(WorldPartitionSubsystemTests::MainPartitionName));

	AddExpectedError(TEXT("Runtime partition 'Missing' not found"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("RenameRuntimePartition of a missing runtime partition succeeded"), WorldPartitionSubsystem->RenameRuntimePartition(WorldPartitionSubsystemTests::MissingName, FName("Renamed")));

	AddExpectedError(TEXT("already exists in runtime partition"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("AddHLODSetup of an existing HLOD setup succeeded"), WorldPartitionSubsystem->AddHLODSetup(WorldPartitionSubsystemTests::MainPartitionName, HLODSetupNames[0]));

	AddExpectedError(TEXT("HLOD setup 'Missing' not found"), EAutomationExpectedErrorFlags::Contains, 2);
	TestFalse(TEXT("RemoveHLODSetup of a missing HLOD setup succeeded"), WorldPartitionSubsystem->RemoveHLODSetup(WorldPartitionSubsystemTests::MainPartitionName, WorldPartitionSubsystemTests::MissingName));
	TestFalse(TEXT("SetHLODSetupLayers of a missing HLOD setup succeeded"), WorldPartitionSubsystem->SetHLODSetupLayers(WorldPartitionSubsystemTests::MainPartitionName, WorldPartitionSubsystemTests::MissingName, TArray<UHLODLayer*>()));

	// The HLODs builder runs from saved packages only
	UPackage* UnsavedPackage = CreatePackage(TEXT("/Game/WorldPartitionTests/SubsystemUnsavedPackage"));
	UnsavedPackage->MarkPackageDirty();
	ON_SCOPE_EXIT
	{
		UnsavedPackage->SetDirtyFlag(false);
		UnsavedPackage->MarkAsGarbage();
	};

	AddExpectedError(TEXT("Save the unsaved packages before building"), EAutomationExpectedErrorFlags::Contains, 2);
	TestFalse(TEXT("BuildHLODs with unsaved packages succeeded"), UWorldPartitionSubsystem::BuildHLODs(World));
	TestFalse(TEXT("DeleteHLODs with unsaved packages succeeded"), UWorldPartitionSubsystem::DeleteHLODs(World));

	AddExpectedError(TEXT("Every element must be a valid HLOD actor"), EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("BuildHLODActors with an invalid actor"), WorldPartitionSubsystem->BuildHLODActors(TArray<AWorldPartitionHLOD*>{ nullptr }), INDEX_NONE);

	// An HLOD actor that no HLOD build created has no source actors to build from
	AWorldPartitionHLOD* HLODActorWithoutSourceActors = World->SpawnActor<AWorldPartitionHLOD>();
	if (TestNotNull(TEXT("Spawned HLOD actor"), HLODActorWithoutSourceActors))
	{
		AddExpectedError(TEXT("has no source actors to build from"), EAutomationExpectedErrorFlags::Contains, 1);
		TestEqual(TEXT("BuildHLODActors with an HLOD actor without source actors"), WorldPartitionSubsystem->BuildHLODActors(TArray<AWorldPartitionHLOD*>{ HLODActorWithoutSourceActors }), INDEX_NONE);
	}

	UWorld* PreviewWorld = UWorld::CreateWorld(EWorldType::EditorPreview, /*bInformEngineOfWorld=*/false, TEXT("WorldPartitionSubsystemPreviewWorld"));
	ON_SCOPE_EXIT
	{
		PreviewWorld->DestroyWorld(/*bInformEngineOfWorld=*/false);
	};

	UWorldPartitionSubsystem* PreviewWorldPartitionSubsystem = UWorld::GetSubsystem<UWorldPartitionSubsystem>(PreviewWorld);
	if (TestNotNull(TEXT("World Partition subsystem of an editor preview world"), PreviewWorldPartitionSubsystem))
	{
		AddExpectedError(TEXT("isn't an editor world"), EAutomationExpectedErrorFlags::Contains, 1);
		TestEqual(TEXT("BuildHLODActors in an editor preview world"), PreviewWorldPartitionSubsystem->BuildHLODActors(TArray<AWorldPartitionHLOD*>()), INDEX_NONE);
	}
	return true;
}

#undef TEST_NAME_ROOT

#endif
