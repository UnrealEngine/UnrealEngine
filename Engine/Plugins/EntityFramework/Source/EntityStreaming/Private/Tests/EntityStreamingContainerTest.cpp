// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Streaming/EntityStreamingAssetUserData.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Streaming/EntityStreamingContainerSpatialIndex.h"
#include "Streaming/EntityStreamingFilters.h"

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

/**
 * The rules between a cell, its prerequisite and its dependent (EntityStreamingStateMachine.h), as the gather applies them:
 * a cell loads under a prerequisite that is only loaded, enters the scene after it, leaves the scene before it and is unloaded before it.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingContainerCellDependenciesTest, TEST_NAME_ROOT ".Container.CellDependencies", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingContainerCellDependenciesTest::RunTest(const FString& Parameters)
{
	using EState = FStreamingCellInstance::EState;

	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestWorld)
	{
		AddError(TEXT("Failed to create test world"));
		return false;
	}

	UEntityStreamingAssetUserData* AssetUserData = NewObject<UEntityStreamingAssetUserData>(TestWorld->PersistentLevel);

	// Cell 0: the always loaded container cell. Cell 1: a spatial cell, the parent. Cell 2: a spatial cell that depends on cell 1, the child.
	auto AddCell = [AssetUserData](bool bInIsSpatial, TArray<int32> InPrerequisites, TArray<int32> InDependents)
	{
		FEntityStreamingCell Cell;
		Cell.Guid = FGuid::NewGuid();
		Cell.Bounds = FBox(FVector::ZeroVector, FVector(100.0));
		Cell.bIsSpatial = bInIsSpatial;
		Cell.StreamingDistance = 1000.0;
		Cell.Prerequisites = MoveTemp(InPrerequisites);
		Cell.Dependents = MoveTemp(InDependents);
		AssetUserData->StreamingCells.Add(Cell);
	};
	AddCell(false, {}, { 1 });
	AddCell(true, { 0 }, { 2 });
	AddCell(true, { 1 }, {});

	FEntityStreamingContainerSpatialIndex Container(AssetUserData);
	Container.InitStreaming(EStreamingGenerationType::PlayInEditor);

	// A source that loads without initializing wants cells loaded and not in the scene, as a LoadOnly streaming filter does.
	TArray<IEntityStreamingContainerInterface::FStreamContext> StreamContexts;
	auto SetSource = [&Container, &StreamContexts](bool bInHasSource, bool bInInit)
	{
		StreamContexts.Reset();
		if (bInHasSource)
		{
			StreamContexts.Add({ .Location = FVector::ZeroVector, .Rotation = FRotator::ZeroRotator, .Velocity = FVector::ZeroVector, .Radius = 50000.0, .bInit = bInInit });
		}
		Container.UpdateStreaming({ .NetMode = NM_Standalone, .DeltaSeconds = 1.0, .StreamContexts = StreamContexts });
	};

	uint32 Frame = 0;
	TSet<FStreamingCellInstance*> LoadSet;
	TSet<FStreamingCellInstance*> UninitSet;
	auto Gather = [&Container, &Frame, &LoadSet, &UninitSet]()
	{
		LoadSet.Reset();
		UninitSet.Reset();
		Container.GatherIntersectingCells(++Frame, LoadSet, UninitSet);
	};

	SetSource(true, false);
	Gather();
	if (!TestEqual(TEXT("Only the parent is requested while it is unloaded"), LoadSet.Num(), 1))
	{
		TestWorld->DestroyWorld(false);
		return false;
	}
	FStreamingCellInstance* Parent = *LoadSet.CreateIterator();

	Parent->State = EState::Loading;
	Gather();
	TestEqual(TEXT("The child is not requested while the parent is loading"), LoadSet.Num(), 0);

	Parent->State = EState::Loaded;
	Gather();
	if (!TestEqual(TEXT("The child is requested under a parent that is only loaded"), LoadSet.Num(), 1))
	{
		TestWorld->DestroyWorld(false);
		return false;
	}
	FStreamingCellInstance* Child = *LoadSet.CreateIterator();
	TestTrue(TEXT("The requested cell is the child"), Child != Parent);
	TestTrue(TEXT("Neither is wanted in the scene"), Parent->InitFrame != Frame && Child->InitFrame != Frame);

	// The source now initializes: the child waits for its parent
	Child->State = EState::Loaded;
	SetSource(true, true);
	Gather();
	TestTrue(TEXT("The parent is wanted in the scene"), Parent->InitFrame == Frame);
	TestTrue(TEXT("The child is not, while its parent is not in the scene"), Child->InitFrame != Frame);

	Parent->State = EState::Initialized;
	Gather();
	TestTrue(TEXT("The child is wanted in the scene once its parent is"), Child->InitFrame == Frame);
	TestEqual(TEXT("Nothing leaves the scene"), UninitSet.Num(), 0);

	// The source stops initializing: the child leaves the scene first
	Child->State = EState::Initialized;
	SetSource(true, false);
	Gather();
	TestTrue(TEXT("The child leaves the scene, not its parent"), UninitSet.Num() == 1 && UninitSet.Contains(Child));

	Child->State = EState::Uninitialize;
	Gather();
	TestEqual(TEXT("The parent waits while the child is leaving the scene"), UninitSet.Num(), 0);

	Child->State = EState::Loaded;
	Gather();
	TestTrue(TEXT("The parent leaves the scene under a child that is only loaded"), UninitSet.Num() == 1 && UninitSet.Contains(Parent));

	// No source: the parent is kept loaded until the child is unloaded
	Parent->State = EState::Loaded;
	SetSource(false, false);
	Gather();
	TestTrue(TEXT("The child is not wanted loaded"), Child->LoadFrame != Frame);
	TestTrue(TEXT("The parent is kept loaded by its child"), Parent->LoadFrame == Frame);

	Child->State = EState::Unloaded;
	Gather();
	TestTrue(TEXT("The parent is not kept once the child is unloaded"), Parent->LoadFrame != Frame);

	// A parent in the scene is not left by a child that is wanted there
	Parent->State = EState::Initialized;
	Child->State = EState::Loaded;
	SetSource(true, true);
	Gather();
	TestEqual(TEXT("A parent in the scene stays under a child wanted in the scene"), UninitSet.Num(), 0);

	Parent->State = EState::Unloaded;
	Child->State = EState::Unloaded;
	TestWorld->DestroyWorld(false);

	return true;
}

/**
 * A filtered cell follows its filters wherever the sources are: HasPendingFilterChange is what gets a container that nothing else
 * keeps active gathered (no source in range, no cell loaded) when a filter state changes, and once after it was initialized.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingContainerFilterChangeTest, TEST_NAME_ROOT ".Container.FilterChange", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingContainerFilterChangeTest::RunTest(const FString& Parameters)
{
	using EState = FStreamingCellInstance::EState;

	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestWorld)
	{
		AddError(TEXT("Failed to create test world"));
		return false;
	}

	UEntityStreamingAssetUserData* AssetUserData = NewObject<UEntityStreamingAssetUserData>(TestWorld->PersistentLevel);

	// Cell 0: the always loaded container cell. Cell 1: a non-spatial cell split from it by a filter (any class stands for the filter).
	UClass* Filter = UObject::StaticClass();

	FEntityStreamingCell ContainerCell;
	ContainerCell.Guid = FGuid::NewGuid();
	ContainerCell.Bounds = FBox(FVector::ZeroVector, FVector(100.0));
	ContainerCell.bIsSpatial = false;
	ContainerCell.Dependents = { 1 };
	AssetUserData->StreamingCells.Add(ContainerCell);

	FEntityStreamingCell FilteredCell;
	FilteredCell.Guid = FGuid::NewGuid();
	FilteredCell.Bounds = FBox(FVector::ZeroVector, FVector(100.0));
	FilteredCell.bIsSpatial = false;
	FilteredCell.Prerequisites = { 0 };
	FilteredCell.Filters.AddDefaulted_GetRef().Filters.Add(Filter);
	AssetUserData->StreamingCells.Add(FilteredCell);

	FEntityStreamingContainerSpatialIndex Container(AssetUserData);
	Container.InitStreaming(EStreamingGenerationType::PlayInEditor);

	// No source at all: only the filters can get this container gathered.
	TArray<IEntityStreamingContainerInterface::FStreamContext> StreamContexts;
	Container.UpdateStreaming({ .NetMode = NM_Standalone, .DeltaSeconds = 1.0, .StreamContexts = StreamContexts });

	uint32 Frame = 0;
	TSet<FStreamingCellInstance*> LoadSet;
	TSet<FStreamingCellInstance*> UninitSet;
	auto Gather = [&Container, &Frame, &LoadSet, &UninitSet]()
	{
		LoadSet.Reset();
		UninitSet.Reset();
		Container.GatherIntersectingCells(++Frame, LoadSet, UninitSet);
	};

	TestTrue(TEXT("A container with filters is gathered once after it was initialized"), Container.HasPendingFilterChange());
	Gather();
	TestEqual(TEXT("A filter nobody set excludes its cell"), LoadSet.Num(), 0);
	TestFalse(TEXT("Nothing pending once gathered"), Container.HasPendingFilterChange());
	TestFalse(TEXT("Nothing else keeps the container gathered"), Container.HasStreamedCells());

	UE::EntityStreaming::SetFilterState(TestWorld, Filter, EEntityStreamingFilterState::Included);
	TestTrue(TEXT("A filter state change is pending until the next gather"), Container.HasPendingFilterChange());
	Gather();
	TestFalse(TEXT("Nothing pending once the change was gathered"), Container.HasPendingFilterChange());
	if (TestEqual(TEXT("The cell is requested once its filter includes it, with no source"), LoadSet.Num(), 1))
	{
		FStreamingCellInstance* Cell = *LoadSet.CreateIterator();
		TestTrue(TEXT("The cell is wanted in the scene"), Cell->InitFrame == Frame);

		// From here the cell keeps the container gathered, and the change the other way is seen as any other.
		Cell->State = EState::Initialized;
		Gather();
		TestTrue(TEXT("An initialized filtered cell keeps the container gathered"), Container.HasStreamedCells());

		UE::EntityStreaming::SetFilterState(TestWorld, Filter, EEntityStreamingFilterState::Excluded);
		TestTrue(TEXT("The change back is pending too"), Container.HasPendingFilterChange());
		Gather();
		TestTrue(TEXT("The cell leaves the scene once its filter excludes it"), UninitSet.Num() == 1 && UninitSet.Contains(Cell));

		Cell->State = EState::Unloaded;
	}

	// The same state again is not a change.
	UE::EntityStreaming::SetFilterState(TestWorld, Filter, EEntityStreamingFilterState::Excluded);
	TestFalse(TEXT("Setting the state a filter already has is not a change"), Container.HasPendingFilterChange());

	TestWorld->DestroyWorld(false);

	return true;
}

} // namespace EntityStreamingTests

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
