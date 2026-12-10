// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "WorldPartition/ActorDescContainer.h"
#include "WorldPartition/WorldPartitionActorDesc.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

struct FActorDescContainerTestAccessor
{
	static void CreateActorDescsFromLoadedWorld(UActorDescContainer& Container, UWorld& World)
	{
		Container.CreateActorDescsFromLoadedWorld(World);
	}
};

namespace WorldPartitionTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActorDescContainerLoadedWorldTest, "System.Engine.WorldPartition.ActorDescContainer.CreateActorDescsFromLoadedWorld", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FActorDescContainerLoadedWorldTest::RunTest(const FString& Parameters)
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		if (!TestNotNull(TEXT("Expected the engine cube mesh"), Cube))
		{
			return false;
		}

		UWorld* World = UWorld::CreateWorld(EWorldType::Inactive, /*bInformEngineOfWorld=*/false, TEXT("ActorDescContainerLoadedWorld"));
		if (!TestNotNull(TEXT("Expected a world"), World))
		{
			return false;
		}
		ON_SCOPE_EXIT { World->DestroyWorld(/*bInformEngineOfWorld=*/false); };

		ULevel* Level = World->PersistentLevel;
		const FVector Locations[] = { FVector(1000.0, 2000.0, 100.0), FVector(-25600.0, 12800.0, 300.0) };
		TArray<AStaticMeshActor*> Actors;
		TArray<FBox> ExpectedRuntimeBounds;
		for (const FVector& Location : Locations)
		{
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.OverrideLevel = Level;
			AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(Location, FRotator::ZeroRotator, SpawnParameters);
			if (!TestNotNull(TEXT("Expected a static mesh actor"), Actor))
			{
				return false;
			}
			Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
			Actors.Add(Actor);

			FBox RuntimeBounds;
			FBox EditorBounds;
			Actor->GetStreamingBounds(RuntimeBounds, EditorBounds);
			TestTrue(TEXT("A registered actor has mesh streaming bounds"), RuntimeBounds.IsValid && RuntimeBounds.GetSize().X > 1.0);
			ExpectedRuntimeBounds.Add(RuntimeBounds);
		}

		// A world loaded without being initialized has no registered components.
		Level->ClearLevelComponents();
		TestFalse(TEXT("Components are unregistered before the descriptors are created"), Actors[0]->GetStaticMeshComponent()->IsRegistered());

		UActorDescContainer* Container = NewObject<UActorDescContainer>(GetTransientPackage());
		Container->SetContainerPackage(World->GetPackage()->GetFName());
		FActorDescContainerTestAccessor::CreateActorDescsFromLoadedWorld(*Container, *World);

		for (int32 Index = 0; Index < Actors.Num(); ++Index)
		{
			const FWorldPartitionActorDesc* ActorDesc = Container->GetActorDesc(Actors[Index]->GetActorGuid());
			if (!TestNotNull(TEXT("Expected a descriptor for each actor"), ActorDesc))
			{
				continue;
			}
			TestTrue(TEXT("The descriptor has the actor location"), ActorDesc->GetActorTransform().GetLocation().Equals(Locations[Index], 0.1));
			const FBox RuntimeBounds = ActorDesc->GetRuntimeBounds();
			TestTrue(TEXT("The descriptor has the mesh runtime bounds, not a point at the actor location"),
				RuntimeBounds.IsValid && RuntimeBounds.Min.Equals(ExpectedRuntimeBounds[Index].Min, 0.1) && RuntimeBounds.Max.Equals(ExpectedRuntimeBounds[Index].Max, 0.1));
		}

		TestFalse(TEXT("The level's components are unregistered again"), Level->bAreComponentsCurrentlyRegistered);
		TestFalse(TEXT("The actors' components are unregistered again"), Actors[0]->GetStaticMeshComponent()->IsRegistered());

		const int32 ActorDescCount = Container->GetActorDescCount();
		Level->UpdateLevelComponents(false);
		FActorDescContainerTestAccessor::CreateActorDescsFromLoadedWorld(*Container, *World);
		TestTrue(TEXT("A level with registered components keeps them registered"), Level->bAreComponentsCurrentlyRegistered && Actors[0]->GetStaticMeshComponent()->IsRegistered());
		TestEqual(TEXT("Updating the descriptors again keeps one descriptor per actor"), Container->GetActorDescCount(), ActorDescCount);

		return true;
	}
}

#endif
