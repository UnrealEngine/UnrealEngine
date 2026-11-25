// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Streaming/EntityStreamingAssetUserData.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Streaming/EntityStreamingContainerSpatialIndex.h"

#include "Engine/Level.h"
#include "Engine/World.h"

#define TEST_NAME_ROOT "System.Engine.EntityStreaming"

namespace EntityStreamingTests
{

/** HasStreamedCells is what keeps a container gathered once every source left it: true when the last gather found a spatial cell that is not Unloaded. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingContainerHasStreamedCellsTest, TEST_NAME_ROOT ".Container.HasStreamedCells", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingContainerHasStreamedCellsTest::RunTest(const FString& Parameters)
{
	using EState = FStreamingCellInstance::EState;

	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestWorld)
	{
		AddError(TEXT("Failed to create test world"));
		return false;
	}

	UEntityStreamingAssetUserData* AssetUserData = NewObject<UEntityStreamingAssetUserData>(TestWorld->PersistentLevel);

	// Cell 0: the always loaded container cell. Cell 1: one spatial cell that depends on it.
	FEntityStreamingCell ContainerCell;
	ContainerCell.Guid = FGuid::NewGuid();
	ContainerCell.Bounds = FBox(FVector::ZeroVector, FVector(100.0));
	ContainerCell.bIsSpatial = false;
	ContainerCell.Dependents = { 1 };
	AssetUserData->StreamingCells.Add(ContainerCell);

	FEntityStreamingCell SpatialCell;
	SpatialCell.Guid = FGuid::NewGuid();
	SpatialCell.Bounds = FBox(FVector::ZeroVector, FVector(100.0));
	SpatialCell.bIsSpatial = true;
	SpatialCell.StreamingDistance = 1000.0;
	SpatialCell.Prerequisites = { 0 };
	AssetUserData->StreamingCells.Add(SpatialCell);

	FEntityStreamingContainerSpatialIndex Container(AssetUserData);
	Container.InitStreaming(EStreamingGenerationType::PlayInEditor);

	TestFalse(TEXT("Only the always loaded cell is initialized"), Container.HasStreamedCells());

	TArray<IEntityStreamingContainerInterface::FStreamContext> StreamContexts;
	StreamContexts.Add({ .Location = FVector::ZeroVector, .Rotation = FRotator::ZeroRotator, .Velocity = FVector::ZeroVector, .Radius = 50000.0, .bInit = true });
	Container.UpdateStreaming({ .NetMode = NM_Standalone, .DeltaSeconds = 1.0, .StreamContexts = StreamContexts });

	uint32 Frame = 0;
	TSet<FStreamingCellInstance*> UnloadedIntersectingSet;
	auto Gather = [&Container, &Frame, &UnloadedIntersectingSet]()
	{
		TSet<FStreamingCellInstance*> InitializedNonIntersectingSet;
		UnloadedIntersectingSet.Reset();
		Container.GatherIntersectingCells(++Frame, UnloadedIntersectingSet, InitializedNonIntersectingSet);
	};

	Gather();

	if (TestEqual(TEXT("The spatial cell is wanted"), UnloadedIntersectingSet.Num(), 1))
	{
		FStreamingCellInstance* Cell = *UnloadedIntersectingSet.CreateIterator();
		TestFalse(TEXT("Wanted but still unloaded"), Container.HasStreamedCells());

		Cell->State = EState::Loading;
		TestFalse(TEXT("Unchanged until the next gather"), Container.HasStreamedCells());
		Gather();
		TestTrue(TEXT("Loading"), Container.HasStreamedCells());

		Cell->State = EState::Initialized;
		Gather();
		TestTrue(TEXT("Initialized"), Container.HasStreamedCells());

		// Every source left: the cell is still initialized, so the container must stay gathered.
		StreamContexts.Reset();
		Container.UpdateStreaming({ .NetMode = NM_Standalone, .DeltaSeconds = 1.0, .StreamContexts = StreamContexts });
		Gather();
		TestTrue(TEXT("Initialized with no source"), Container.HasStreamedCells());

		Cell->State = EState::Unloaded;
		Gather();
		TestFalse(TEXT("Unloaded again"), Container.HasStreamedCells());
	}

	TestWorld->DestroyWorld(false);

	return true;
}

} // namespace EntityStreamingTests

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
