// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Tests/RuntimeGen/PCGRuntimeGenTestCommon.h"

#include "PCGComponent.h"
#include "PCGGraph.h"
#include "PCGManagedResource.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSubsystem.h"
#include "ChangeTracking/PCGChangeTrackingRegistry.h"
#include "Elements/PCGCullPointsOutsideActorBounds.h"
#include "Elements/PCGDataFromActor.h"
#include "Elements/PCGHiGenGridSize.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"
#include "RuntimeGen/PCGGenSourceManager.h"
#include "RuntimeGen/PCGRuntimeGenExecutionSource.h"
#include "RuntimeGen/PCGRuntimeGenScheduler.h"
#include "RuntimeGen/GenSources/PCGGenSourceComponent.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGCreatePoints.h"
#include "Grid/PCGPartitionActor.h"
#include "Tests/PCGTestsCommon.h"
#include "Tests/Elements/PCGGetActorPropertyTest.h"

#include "Algo/AllOf.h"
#include "Components/BoxComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Grid/PCGGridDescriptor.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopedCVar.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace
{
void ConfigurePointGraph(PCGTestsCommon::FRuntimeGenTestWorld& Fixture, const FVector& Offset)
{
	TArray<FTransform> Transforms;

	for (double X : { -50.0, 50.0 })
	{
		for (double Y : { -50.0, 50.0 })
		{
			Transforms.Emplace(Offset + FVector(X, Y, 0.0));
		}
	}

	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Fixture.Graph.Get(), Transforms);
	CastChecked<UPCGCreatePointsSettings>(PointsNode->GetSettings())->bCullPointsOutsideVolume = true;
	Fixture.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, Fixture.Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
}

bool HasGeneratedFourCells(const PCGTestsCommon::FRuntimeGenTestWorld& Fixture)
{
	const TArray<UPCGComponent*> LocalComponents = Fixture.GetLocalComponents();

	if (LocalComponents.Num() != 4)
	{
		return false;
	}

	for (const UPCGComponent* LocalComponent : LocalComponents)
	{
		if (!LocalComponent->bGenerated || LocalComponent->IsGenerating())
		{
			return false;
		}
	}

	return true;
}

bool CheckGeneratedPoints(FAutomationTestBase& Test, PCGTestsCommon::FRuntimeGenTestWorld& Fixture, const FVector& Offset)
{
	for (UPCGComponent* LocalComponent : Fixture.GetLocalComponents())
	{
		APCGPartitionActor* Partition = CastChecked<APCGPartitionActor>(LocalComponent->GetOwner());
		Test.TestEqual("Partition belongs to the test world", Partition->GetWorld(), Fixture.World.Get());
		Test.TestTrue("Runtime partition is transient", Partition->HasAnyFlags(RF_Transient));

		const FIntVector Coord = Partition->GetGridCoord();
		Test.TestTrue("Partition overlaps component bounds", (Coord.X == -1 || Coord.X == 0) && (Coord.Y == -1 || Coord.Y == 0) && Coord.Z == 0);
		const FVector ExpectedCenter = (FVector(Coord) + FVector(0.5)) * 400.0 + Offset;
		Test.TestTrue("Runtime cell center includes offset", Partition->GetActorLocation().Equals(ExpectedCenter));

		const FPCGDataCollection& Output = LocalComponent->GetGeneratedGraphOutput();
		Test.TestEqual("Local graph produced output", Output.TaggedData.Num(), 1);

		if (Output.TaggedData.Num() != 1)
		{
			return false;
		}

		const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Output.TaggedData[0].Data);
		Test.TestNotNull("CPU point output", Points);

		if (Points == nullptr)
		{
			return false;
		}

		Test.TestEqual("One generated point", Points->GetNumPoints(), 1);

		if (Points->GetNumPoints() != 1)
		{
			return false;
		}

		const FVector ExpectedPoint = Offset + FVector(Coord.X == -1 ? -50.0 : 50.0, Coord.Y == -1 ? -50.0 : 50.0, 0.0);
		Test.TestTrue("Point was culled to its cell", Points->GetConstTransformValueRange()[0].GetLocation().Equals(ExpectedPoint));
	}

	return true;
}

bool CheckSourceCleanupAndReturn(FAutomationTestBase& Test, PCGTestsCommon::FRuntimeGenTestWorld& Fixture, const FVector& SourceLocation)
{
	Fixture.SetGenerationSourceLocation(FVector(1000000.0));

	if (!Fixture.TickUntil(Test, TEXT("runtime partition cleanup"), [&Fixture]() { return Fixture.GetLocalComponents().IsEmpty(); }))
	{
		return false;
	}

	Fixture.SetGenerationSourceLocation(SourceLocation);

	return Fixture.TickUntil(Test, TEXT("regeneration after source returns"), [&Fixture]() { return HasGeneratedFourCells(Fixture); });
}

bool CheckGridOffsetRefresh(FAutomationTestBase& Test, PCGTestsCommon::FRuntimeGenTestWorld& Fixture, const FVector& Offset)
{
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset + FVector(200.0, 200.0, 0.0), /*bNotifyChange=*/true);

	return Fixture.TickUntil(Test, TEXT("regeneration on the translated grid"), [&Fixture, &Offset]()
		{
			const TArray<UPCGComponent*> LocalComponents = Fixture.GetLocalComponents();
			return LocalComponents.Num() == 1 && LocalComponents[0]->bGenerated && !LocalComponents[0]->IsGenerating()
				&& LocalComponents[0]->GetOwner()->GetActorLocation().Equals(Offset + FVector(0.0, 0.0, 200.0));
		});
}

}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRuntimeGenSourceDestructionTest, FPCGTestBaseClass, "Plugins.PCG.RuntimeGeneration.GenSource.Destruction", PCGTestsCommon::TestFlags)

bool FPCGRuntimeGenSourceDestructionTest::RunTest(const FString&)
{
	for (int32 Iteration = 0; Iteration < 2; ++Iteration)
	{
		{
			PCGTestsCommon::FRuntimeGenTestWorld Fixture;
			UPCGSubsystem* Subsystem = UPCGSubsystem::GetInstance(Fixture.World.Get());
			TestNotNull("Test world subsystem", Subsystem);

			if (Subsystem == nullptr)
			{
				return false;
			}

			FPCGGenSourceManager* Manager = Subsystem->GetGenSourceManager();
			TestNotNull("Test world generation source manager", Manager);

			if (Manager == nullptr)
			{
				return false;
			}

			// Exercise fallback cleanup without OnUnregister or OnComponentDestroyed, as needed during Blueprint reconstruction.
			UPCGGenSourceComponent* Source = NewObject<UPCGGenSourceComponent>(Fixture.Component->GetOwner(), NAME_None, RF_Transient);
			TestNotNull("Generation source", Source);

			if (Source == nullptr)
			{
				return false;
			}

			TestTrue("Source is tracked in its own world", Manager->RegisterGenSource(Source));
			// Mirror UActorComponent::BeginDestroy so the owner does not keep a garbage component until the purge.
			Source->GetOwner()->RemoveOwnedComponent(Source);
			Source->MarkAsGarbage();
			TestFalse("Garbage source is removed before purge", Manager->GetAllGenSources(Subsystem->GetPCGWorldActor()).Contains(Source));
		}

		// Purge the previous world's objects while the editor's current world still exists.
		CollectGarbage(RF_NoFlags, true);
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRuntimeGenPendingCellsTest, FPCGTestBaseClass, "Plugins.PCG.RuntimeGeneration.PendingCells", PCGTestsCommon::TestFlags)

bool FPCGRuntimeGenPendingCellsTest::RunTest(const FString&)
{
	FScopedCVar<int32> GenerationLimit(TEXT("pcg.RuntimeGeneration.NumGeneratingComponents"), 1);
	PCGTestsCommon::FRuntimeGenTestWorld Fixture;
	ConfigurePointGraph(Fixture, FVector::ZeroVector);
	Fixture.Start();

	UPCGSubsystem* Subsystem = UPCGSubsystem::GetInstance(Fixture.World.Get());
	TestNotNull("Subsystem", Subsystem);
	if (Subsystem == nullptr)
	{
		return false;
	}

	FPCGRuntimeGenScheduler* Scheduler = Subsystem->GetRuntimeGenScheduler();
	TestNotNull("Scheduler", Scheduler);
	if (Scheduler == nullptr)
	{
		return false;
	}

	Fixture.Tick();
	TestFalse("No pending cells after registration refresh drains without a generation source", Scheduler->IsGenerationPending(Fixture.Component.Get()));
	Fixture.SetGenerationSourceLocation(FVector::ZeroVector);
	if (!Fixture.TickUntil(*this, TEXT("first scheduled cell"), [&Fixture]() { return !Fixture.GetLocalComponents().IsEmpty(); }))
	{
		return false;
	}

	TestEqual("Only one cell has been scheduled", Fixture.GetLocalComponents().Num(), 1);
	TestTrue("Original source reports remaining queued cells without unbounded work", Scheduler->IsGenerationPending(Fixture.Component.Get()));
	if (!Fixture.TickUntil(*this, TEXT("all cells generated"), [&Fixture]() { return HasGeneratedFourCells(Fixture); }))
	{
		return false;
	}

	TestFalse("Original source stops reporting pending after its queue drains", Scheduler->IsGenerationPending(Fixture.Component.Get()));
	const TArray<UPCGComponent*> Cells = Fixture.GetLocalComponents();
	if (Cells.Num() != 4)
	{
		AddError(TEXT("Expected four generated cells"));
		return false;
	}

	UPCGComponent* RefreshedCell = Cells[0];
	UPCGComponent* OtherCell = Cells[1];
	TestNotNull("Refreshed cell", RefreshedCell);
	TestNotNull("Other cell", OtherCell);
	if (RefreshedCell == nullptr || OtherCell == nullptr)
	{
		return false;
	}

	Subsystem->RefreshRuntimeGenExecutionSource(RefreshedCell, EPCGChangeType::Node);
	TestTrue("Original source includes a deferred cell refresh", Scheduler->IsGenerationPending(Fixture.Component.Get()));
	TestTrue("Refreshed cell reports pending", Scheduler->IsGenerationPending(RefreshedCell));
	TestFalse("Another cell does not inherit pending state", Scheduler->IsGenerationPending(OtherCell));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRuntimeGenUnshiftedPartitionTest, FPCGTestBaseClass, "Plugins.PCG.RuntimeGeneration.PartitionLifecycle.Unshifted", PCGTestsCommon::TestFlags)

bool FPCGRuntimeGenUnshiftedPartitionTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorld Fixture;
	ConfigurePointGraph(Fixture, FVector::ZeroVector);

	// The fixture owns the graph before it is assigned to a registered component.
	CollectGarbage(RF_NoFlags);
	Fixture.Start();

	for (int32 TickIndex = 0; TickIndex < 10; ++TickIndex)
	{
		Fixture.Tick();
	}

	UTEST_EQUAL("No partitions without a generation source", Fixture.GetLocalComponents().Num(), 0);

	Fixture.SetGenerationSourceLocation(FVector::ZeroVector);

	if (!Fixture.TickUntil(*this, TEXT("four generated partitions"), [&Fixture]() { return HasGeneratedFourCells(Fixture); }))
	{
		return false;
	}

	if (!CheckGeneratedPoints(*this, Fixture, FVector::ZeroVector))
	{
		return false;
	}

	if (!CheckSourceCleanupAndReturn(*this, Fixture, FVector::ZeroVector))
	{
		return false;
	}

	return CheckGridOffsetRefresh(*this, Fixture, FVector::ZeroVector);
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRuntimeGenMultipleComponentsTest, FPCGTestBaseClass, "Plugins.PCG.RuntimeGeneration.MultipleComponents", PCGTestsCommon::TestFlags)

bool FPCGRuntimeGenMultipleComponentsTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorld Fixture;
	ConfigurePointGraph(Fixture, FVector::ZeroVector);

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	AActor* ShiftedActor = Fixture.World->SpawnActor<AActor>(SpawnParameters);
	TestNotNull("Second component owner", ShiftedActor);

	if (ShiftedActor == nullptr)
	{
		return false;
	}

	UBoxComponent* Bounds = NewObject<UBoxComponent>(ShiftedActor, NAME_None, RF_Transient);
	Bounds->SetBoxExtent(FVector(100.0));
	ShiftedActor->SetRootComponent(Bounds);
	ShiftedActor->AddInstanceComponent(Bounds);
	Bounds->RegisterComponent();

	// Overlapping bounds and identical cell coordinates expose accidental sharing between the two grids.
	UPCGComponent* ShiftedComponent = NewObject<UPCGComponent>(ShiftedActor, NAME_None, RF_Transient, Fixture.Component.Get());
	ShiftedActor->AddInstanceComponent(ShiftedComponent);
	ShiftedComponent->SetGraph(Fixture.Graph.Get());
	ShiftedComponent->GridCellOffset = FVector(25.0, 25.0, 0.0);
	ShiftedComponent->RegisterComponent();

	UPCGSubsystem* Subsystem = UPCGSubsystem::GetInstance(Fixture.World.Get());
	Subsystem->RegisterOrUpdateExecutionSource(ShiftedComponent);
	Fixture.Start();
	Fixture.SetGenerationSourceLocation(FVector::ZeroVector);

	const FPCGGridDescriptor UnshiftedDescriptor = Fixture.Component->GetGridDescriptor(400);
	const FPCGGridDescriptor ShiftedDescriptor = ShiftedComponent->GetGridDescriptor(400);

	// Repeat after cleanup to exercise partition pooling as well as initial allocation.
	for (int32 GenerationIndex = 0; GenerationIndex < 2; ++GenerationIndex)
	{
		if (!Fixture.TickUntil(*this, TEXT("both runtime components generating four cells"), [&Fixture, ShiftedComponent]()
			{
				int32 ShiftedCount = 0;

				for (TActorIterator<APCGPartitionActor> It(Fixture.World.Get()); It; ++It)
				{
					if (const UPCGComponentBase* Local = It->GetLocalComponentBase(ShiftedComponent))
					{
						if (!Local->bGenerated || Local->IsGenerating())
						{
							return false;
						}

						++ShiftedCount;
					}
				}

				return ShiftedCount == 4 && HasGeneratedFourCells(Fixture);
			}))
		{
			return false;
		}

		CheckGeneratedPoints(*this, Fixture, FVector::ZeroVector);

		for (UPCGComponent* Local : Fixture.GetLocalComponents())
		{
			APCGPartitionActor* UnshiftedPartition = CastChecked<APCGPartitionActor>(Local->GetOwner());
			const FIntVector Coord = UnshiftedPartition->GetGridCoord();
			APCGPartitionActor* ShiftedPartition = Subsystem->GetRegisteredPCGPartitionActor(ShiftedDescriptor, Coord);
			TestNotNull("Shifted partition at matching coordinates", ShiftedPartition);

			if (ShiftedPartition == nullptr)
			{
				return false;
			}

			TestNotEqual("Different offsets have distinct partition actors", UnshiftedPartition, ShiftedPartition);
			TestEqual("Unshifted descriptor resolves its own actor", Subsystem->GetRegisteredPCGPartitionActor(UnshiftedDescriptor, Coord), UnshiftedPartition);
			TestNull("Unshifted actor has no shifted component mapping", UnshiftedPartition->GetLocalComponentBase(ShiftedComponent));
			TestNull("Shifted actor has no unshifted component mapping", ShiftedPartition->GetLocalComponentBase(Fixture.Component.Get()));
			TestTrue("Shifted actor location includes offset", ShiftedPartition->GetActorLocation().Equals(UnshiftedPartition->GetActorLocation() + ShiftedComponent->GridCellOffset));

			UPCGComponentBase* ShiftedLocal = ShiftedPartition->GetLocalComponentBase(ShiftedComponent);
			TestNotNull("Shifted actor maps to its original component", ShiftedLocal);

			if (ShiftedLocal == nullptr)
			{
				return false;
			}

			const FPCGDataCollection& Output = ShiftedLocal->GetGeneratedGraphOutput();
			TestEqual("Shifted local produced output", Output.TaggedData.Num(), 1);

			if (Output.TaggedData.Num() != 1)
			{
				return false;
			}

			const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Output.TaggedData[0].Data);
			TestNotNull("Shifted CPU point output", Points);

			if (Points == nullptr)
			{
				return false;
			}

			TestEqual("Shifted cell generated one point", Points->GetNumPoints(), 1);
		}

		if (GenerationIndex == 1)
		{
			break;
		}

		Fixture.SetGenerationSourceLocation(FVector(1000000.0));

		if (!Fixture.TickUntil(*this, TEXT("both components cleaning up"), [&Fixture, ShiftedComponent]()
			{
				for (TActorIterator<APCGPartitionActor> It(Fixture.World.Get()); It; ++It)
				{
					if (It->GetLocalComponentBase(Fixture.Component.Get()) || It->GetLocalComponentBase(ShiftedComponent))
					{
						return false;
					}
				}

				return true;
			}))
		{
			return false;
		}

		Fixture.SetGenerationSourceLocation(FVector::ZeroVector);
	}

	// Matching offsets should allow both components to share the same partition actors again.
	PCGTestsCommon::SetComponentGridCellOffset(ShiftedComponent, FVector::ZeroVector, /*bNotifyChange=*/true);

	return Fixture.TickUntil(*this, TEXT("both components sharing the unshifted grid"), [&Fixture, ShiftedComponent]()
		{
			if (!HasGeneratedFourCells(Fixture))
			{
				return false;
			}

			int32 SharedCount = 0;

			for (TActorIterator<APCGPartitionActor> It(Fixture.World.Get()); It; ++It)
			{
				if (const UPCGComponentBase* Local = It->GetLocalComponentBase(ShiftedComponent))
				{
					if (!Local->bGenerated || Local->IsGenerating() || !It->GetLocalComponentBase(Fixture.Component.Get()))
					{
						return false;
					}

					++SharedCount;
				}
			}

			return SharedCount == 4;
		});
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRuntimeGenShiftedPartitionTest, FPCGTestBaseClass, "Plugins.PCG.RuntimeGeneration.PartitionLifecycle.Shifted", PCGTestsCommon::TestFlags)

bool FPCGRuntimeGenShiftedPartitionTest::RunTest(const FString&)
{
	const FVector Offset(200.0, -200.0, 0.0);
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.BoundsCenter = Offset;

	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset);
	ConfigurePointGraph(Fixture, Offset);

	// The fixture owns the graph before it is assigned to a registered component.
	CollectGarbage(RF_NoFlags);
	Fixture.Start();

	for (int32 TickIndex = 0; TickIndex < 10; ++TickIndex)
	{
		Fixture.Tick();
	}

	UTEST_EQUAL("No partitions without a generation source", Fixture.GetLocalComponents().Num(), 0);

	Fixture.SetGenerationSourceLocation(Offset);

	if (!Fixture.TickUntil(*this, TEXT("four generated partitions"), [&Fixture]() { return HasGeneratedFourCells(Fixture); }))
	{
		return false;
	}

	if (!CheckGeneratedPoints(*this, Fixture, Offset))
	{
		return false;
	}

	if (!CheckSourceCleanupAndReturn(*this, Fixture, Offset))
	{
		return false;
	}

	return CheckGridOffsetRefresh(*this, Fixture, Offset);
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRuntimeGenEditorVisibilityTest, FPCGTestBaseClass, "Plugins.PCG.RuntimeGeneration.EditorVisibility", PCGTestsCommon::TestFlags)

bool FPCGRuntimeGenEditorVisibilityTest::RunTest(const FString&)
{
	FPCGModule::GetMutableChangeTrackingRegistry().RegisterTerrainClass(APCGUnitTestDummyActor::StaticClass());
	ON_SCOPE_EXIT
	{
		FPCGModule::GetMutableChangeTrackingRegistry().UnregisterTerrainClass(APCGUnitTestDummyActor::StaticClass());
	};

	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.bCreateEditorWorld = true;

	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	ConfigurePointGraph(Fixture, FVector::ZeroVector);

	// Spawns one cube per cell, so every local component has a managed component to hide.
	UPCGNode* MeshPointsNode = PCGTestsCommon::AddCreatePointsNode(Fixture.Graph.Get(), { FTransform(FVector(-50.0, -50.0, 0.0)), FTransform(FVector(-50.0, 50.0, 0.0)), FTransform(FVector(50.0, -50.0, 0.0)), FTransform(FVector(50.0, 50.0, 0.0)) });
	CastChecked<UPCGCreatePointsSettings>(MeshPointsNode->GetSettings())->bCullPointsOutsideVolume = true;

	UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
	UPCGNode* SpawnerNode = Fixture.Graph->AddNodeOfType(SpawnerSettings);
	FPCGMeshSelectorWeightedStructEntry& MeshEntry = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorWeightedStruct>().MeshEntries.Emplace_GetRef();
	MeshEntry.Descriptor.InitializeAs<FPCGStaticMeshDescriptorWrapper>();
	MeshEntry.Descriptor.GetMutable<FPCGStaticMeshDescriptorWrapper>().Descriptor.StaticMesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")));
	SpawnerSettings->bSynchronousLoad = true;
	Fixture.Graph->AddEdge(MeshPointsNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);

	// Unconnected, it only makes the graph track the terrain class.
	UPCGDataFromActorSettings* TerrainSettings = nullptr;
	Fixture.Graph->AddNodeOfType(TerrainSettings);
	TerrainSettings->ActorSelector.ActorFilter = EPCGActorFilter::AllWorldActors;
	TerrainSettings->ActorSelector.ActorSelection = EPCGActorSelection::ByClass;
	TerrainSettings->ActorSelector.ActorSelectionClass = APCGUnitTestDummyActor::StaticClass();

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	APCGUnitTestDummyActor* Terrain = Fixture.World->SpawnActor<APCGUnitTestDummyActor>(SpawnParameters);
	UTEST_NOT_NULL("Terrain actor", Terrain);

	Fixture.Start();
	Fixture.SetGenerationSourceLocation(FVector::ZeroVector);

	auto AreResourcesHidden = [&Fixture](bool bExpectedHidden)
	{
		const TArray<UPCGComponent*> LocalComponents = Fixture.GetLocalComponents();
		return !LocalComponents.IsEmpty() && Algo::AllOf(LocalComponents, [bExpectedHidden](const UPCGComponent* LocalComponent)
		{
			int32 NumResources = 0;
			bool bAllMatch = true;
			LocalComponent->ForEachConstManagedResource([bExpectedHidden, &NumResources, &bAllMatch](const UPCGManagedResource* InResource)
			{
				++NumResources;
				bAllMatch &= InResource->IsHiddenInEditor() == bExpectedHidden;
			});

			return NumResources > 0 && bAllMatch;
		});
	};

	// The visibility tracker runs before the scheduler within a subsystem tick, so each check below ticks once more after the change.
	UTEST_TRUE("Four generated partitions", Fixture.TickUntil(*this, TEXT("four generated partitions"), [&Fixture]() { return HasGeneratedFourCells(Fixture); }));
	Fixture.Tick();
	UTEST_TRUE("Resources visible with the terrain", AreResourcesHidden(false));

	Terrain->SetIsTemporarilyHiddenInEditor(true);
	Fixture.Tick();
	UTEST_TRUE("Resources hidden with the terrain", AreResourcesHidden(true));

	// Partitions go back to the pool and are taken again.
	UTEST_TRUE("Regeneration while the terrain is hidden", CheckSourceCleanupAndReturn(*this, Fixture, FVector::ZeroVector));
	Fixture.Tick();
	UTEST_TRUE("Regenerated resources hidden with the terrain", AreResourcesHidden(true));

	Terrain->SetIsTemporarilyHiddenInEditor(false);
	Fixture.Tick();
	UTEST_TRUE("Resources visible again with the terrain", AreResourcesHidden(false));

	AActor* OriginalOwner = Fixture.Component->GetOwner();
	OriginalOwner->SetIsTemporarilyHiddenInEditor(true);
	Fixture.Tick();
	UTEST_TRUE("Resources hidden with the original component owner", AreResourcesHidden(true));

	OriginalOwner->SetIsTemporarilyHiddenInEditor(false);
	Fixture.Tick();
	UTEST_TRUE("Resources visible again with the original component owner", AreResourcesHidden(false));

	return true;
}

#if PCG_PROFILING_ENABLED

namespace
{
void EnableActorComponentlessGeneration(PCGTestsCommon::FRuntimeGenTestWorld& Fixture)
{
	FBoolProperty* Property = FindFProperty<FBoolProperty>(UPCGComponent::StaticClass(), "bUseActorComponentlessGeneration");
	check(Property);
	Property->SetPropertyValue_InContainer(Fixture.Component.Get(), true);
}

UPCGNode* ConfigureHierarchicalPointGraph(PCGTestsCommon::FRuntimeGenTestWorld& Fixture, const FVector& Center)
{
	TArray<FTransform> Transforms;

	for (double X : { -50.0, 50.0 })
	{
		for (double Y : { -50.0, 50.0 })
		{
			Transforms.Emplace(Center + FVector(X, Y, 0.0));
		}
	}

	// Create points on the 800 cm parent grid, then transfer them to the 400 cm children before culling.
	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Fixture.Graph.Get(), Transforms);
	UPCGHiGenGridSizeSettings* GridSettings = nullptr;
	UPCGNode* GridNode = Fixture.Graph->AddNodeOfType<UPCGHiGenGridSizeSettings>(GridSettings);
	FEnumProperty* GridProperty = FindFProperty<FEnumProperty>(UPCGHiGenGridSizeSettings::StaticClass(), "HiGenGridSize");
	check(GridProperty);
	GridProperty->GetUnderlyingProperty()->SetIntPropertyValue(GridProperty->ContainerPtrToValuePtr<void>(GridSettings), static_cast<int64>(EPCGHiGenGrid::Grid4));

	UPCGCullPointsOutsideActorBoundsSettings* CullSettings = nullptr;
	UPCGNode* CullNode = Fixture.Graph->AddNodeOfType<UPCGCullPointsOutsideActorBoundsSettings>(CullSettings);
	Fixture.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, GridNode, PCGPinConstants::DefaultInputLabel);
	Fixture.Graph->AddEdge(GridNode, PCGPinConstants::DefaultOutputLabel, CullNode, PCGPinConstants::DefaultInputLabel);
	Fixture.Graph->AddEdge(CullNode, PCGPinConstants::DefaultOutputLabel, Fixture.Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);

	return CullNode;
}

TArray<IPCGGraphExecutionSource*> GetLocalSources(const PCGTestsCommon::FRuntimeGenTestWorld& Fixture)
{
	TArray<IPCGGraphExecutionSource*> Sources;

	for (UPCGComponent* Component : Fixture.GetLocalComponents())
	{
		Sources.Add(Component);
	}

	for (TObjectIterator<UPCGRuntimeGenExecutionSource> It; It; ++It)
	{
		if (IsValid(*It) && It->GetOwningSource() == Fixture.Component.Get() && It->IsLocalSource())
		{
			Sources.Add(*It);
		}
	}

	return Sources;
}

bool WaitForGeneratedSources(FAutomationTestBase& Test, PCGTestsCommon::FRuntimeGenTestWorld& Fixture, int32 ExpectedCount)
{
	return Fixture.TickUntil(Test, TEXT("hierarchical runtime generation"), [&Fixture, ExpectedCount]()
		{
			const TArray<IPCGGraphExecutionSource*> Sources = GetLocalSources(Fixture);
			bool bAllGenerated = Sources.Num() == ExpectedCount;

			for (IPCGGraphExecutionSource* Source : Sources)
			{
				IPCGGraphExecutionState& State = Source->GetExecutionState();
				FPCGGraphExecutionInspection& Inspection = State.GetInspection();

				// Locals are created by the scheduler before their graphs execute on the next subsystem tick.
				if (!Inspection.IsInspecting())
				{
					Inspection.EnableInspection();
				}

				bAllGenerated &= State.IsGenerated() && !State.IsGenerating();
			}

			return bAllGenerated;
		});
}

bool CheckHierarchicalOutput(FAutomationTestBase& Test, PCGTestsCommon::FRuntimeGenTestWorld& Fixture, UPCGNode* CullNode, const FVector& GridOffset, const FVector& Center)
{
	int32 ParentCount = 0;
	int32 ChildCount = 0;
	TArray<FVector> GeneratedPositions;

	for (IPCGGraphExecutionSource* Source : GetLocalSources(Fixture))
	{
		const IPCGGraphExecutionState& State = Source->GetExecutionState();
		const uint32 GridSize = State.GetGenerationGridSize();
		const FPCGGridDescriptor Descriptor = State.GetGridDescriptor(GridSize);
		const FVector ExpectedCenter = (FVector(State.GetGenerationGridCoords()) + FVector(0.5)) * GridSize + GridOffset;
		Test.TestEqual("Local descriptor retains grid offset", Descriptor.GetGridOffset(), GridOffset);
		Test.TestTrue("Local transform includes grid offset", State.GetTransform().GetLocation().Equals(ExpectedCenter));

		if (GridSize == 800)
		{
			++ParentCount;
			continue;
		}

		Test.TestEqual("Child grid size", GridSize, 400u);
		++ChildCount;
		int32 OutputCount = 0;
		State.GetInspection().VisitInspectionCache([&Test, CullNode, &OutputCount, &GeneratedPositions](const FPCGStack& Stack, TSharedPtr<FPCGDataCollection> Data)
			{
				const TArray<FPCGStackFrame>& Frames = Stack.GetStackFrames();

				if (Frames.IsEmpty() || Frames.Last().GetObject_GameThread<UPCGPin>() != CullNode->GetOutputPin(PCGPinConstants::DefaultOutputLabel))
				{
					return;
				}

				++OutputCount;
				Test.TestEqual("Child has point output from its parent", Data->TaggedData.Num(), 1);

				if (Data->TaggedData.Num() != 1)
				{
					return;
				}

				const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Data->TaggedData[0].Data);
				Test.TestNotNull("Child CPU points", Points);

				if (Points == nullptr)
				{
					return;
				}

				Test.TestEqual("One point survives child culling", Points->GetNumPoints(), 1);

				if (Points->GetNumPoints() == 1)
				{
					GeneratedPositions.Add(Points->GetConstTransformValueRange()[0].GetLocation());
				}
			});
		Test.TestEqual("Child cull output was captured", OutputCount, 1);
	}

	Test.TestEqual("One parent grid cell", ParentCount, 1);
	Test.TestEqual("Four child grid cells", ChildCount, 4);

	for (double X : { -50.0, 50.0 })
	{
		for (double Y : { -50.0, 50.0 })
		{
			Test.TestTrue("Parent point reaches its child", GeneratedPositions.Contains(Center + FVector(X, Y, 0.0)));
		}
	}

	return !Test.HasAnyErrors();
}

bool CheckHierarchicalLifecycle(FAutomationTestBase& Test, PCGTestsCommon::FRuntimeGenTestWorld& Fixture, UPCGNode* CullNode, const FVector& Offset)
{
	const FVector Center = Offset + FVector(400.0, 400.0, 0.0);
	Fixture.SetGenerationSourceLocation(Center);

	if (!WaitForGeneratedSources(Test, Fixture, 5) || !CheckHierarchicalOutput(Test, Fixture, CullNode, Offset, Center))
	{
		return false;
	}

	// Exercise the direct local refresh path while the owner already describes a different offset.
	IPCGGraphExecutionSource* LocalSource = GetLocalSources(Fixture)[0];
	IPCGGraphExecutionState& LocalState = LocalSource->GetExecutionState();
	IPCGGraphExecutionSource* OriginalSource = LocalState.GetOriginalSource();
	const FPCGGridDescriptor OldDescriptor = LocalState.GetGridDescriptor(LocalState.GetGenerationGridSize());
	const FIntVector OldCoords = LocalState.GetGenerationGridCoords();

	if (UPCGRuntimeGenExecutionSource* RuntimeOriginal = Cast<UPCGRuntimeGenExecutionSource>(OriginalSource))
	{
		FBoolProperty* Use2DGridProperty = FindFProperty<FBoolProperty>(UPCGGraph::StaticClass(), "bUse2DGrid");
		Test.TestNotNull("Graph grid dimensionality property", Use2DGridProperty);

		if (Use2DGridProperty == nullptr)
		{
			return false;
		}

		// Change the owner without refreshing so the old local source remains available for cleanup.
		Use2DGridProperty->SetPropertyValue_InContainer(Fixture.Graph.Get(), false);
		const FPCGGridDescriptor NewDescriptor = RuntimeOriginal->GetGridDescriptor(OldDescriptor.GetGridSize());
		Test.TestFalse("Original source follows the owner's new 3D grid", NewDescriptor.Is2DGrid());
		Test.TestTrue("Existing local source retains its 2D grid", LocalState.Use2DGrid());
		Test.TestTrue("Existing local descriptor remains unchanged", LocalState.GetGridDescriptor(OldDescriptor.GetGridSize()) == OldDescriptor);
		Test.TestTrue("Old grid still resolves its local source", RuntimeOriginal->GetLocalSource(OldDescriptor, OldCoords) == LocalSource);
		Test.TestNull("New 3D grid cannot reuse a 2D local source", RuntimeOriginal->GetLocalSource(NewDescriptor, OldCoords));
		Use2DGridProperty->SetPropertyValue_InContainer(Fixture.Graph.Get(), OldDescriptor.Is2DGrid());
	}

	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset + FVector(400.0, 400.0, 0.0));
	Test.TestTrue("Existing local descriptor retains its old offset", LocalState.GetGridDescriptor(OldDescriptor.GetGridSize()) == OldDescriptor);
	UPCGSubsystem::GetInstance(Fixture.World.Get())->RefreshRuntimeGenExecutionSource(LocalSource, EPCGChangeType::GenerationGrid);
	Test.TestNull("Local refresh removes the old grid mapping", OriginalSource->GetExecutionState().GetLocalSource(OldDescriptor, OldCoords));
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset);

	if (!WaitForGeneratedSources(Test, Fixture, 5))
	{
		return false;
	}

	Fixture.SetGenerationSourceLocation(FVector(1000000.0));

	if (!Fixture.TickUntil(Test, TEXT("all hierarchical sources cleaned up"), [&Fixture]() { return GetLocalSources(Fixture).IsEmpty(); }))
	{
		return false;
	}

	Fixture.SetGenerationSourceLocation(Center);

	if (!WaitForGeneratedSources(Test, Fixture, 5) || !CheckHierarchicalOutput(Test, Fixture, CullNode, Offset, Center))
	{
		return false;
	}

	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset + FVector(400.0, 400.0, 0.0), /*bNotifyChange=*/true);

	if (!WaitForGeneratedSources(Test, Fixture, 8))
	{
		return false;
	}

	for (IPCGGraphExecutionSource* Source : GetLocalSources(Fixture))
	{
		const IPCGGraphExecutionState& State = Source->GetExecutionState();
		Test.TestEqual("No sources remain on the previous grid", State.GetGridDescriptor(State.GetGenerationGridSize()).GetGridOffset(), Fixture.Component->GridCellOffset);
	}

	// A deferred refresh must retire old grid keys even when their cells still overlap the original bounds.
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset);
	UPCGSubsystem::GetInstance(Fixture.World.Get())->RefreshRuntimeGenExecutionSource(Fixture.Component.Get(), EPCGChangeType::Settings);

	if (!WaitForGeneratedSources(Test, Fixture, 5) || !CheckHierarchicalOutput(Test, Fixture, CullNode, Offset, Center))
	{
		return false;
	}

	return !Test.HasAnyErrors();
}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRuntimeGenHiGenUnshiftedTest, FPCGTestBaseClass, "Plugins.PCG.RuntimeGeneration.HiGen.Unshifted", PCGTestsCommon::TestFlags)

bool FPCGRuntimeGenHiGenUnshiftedTest::RunTest(const FString&)
{
	const FVector Offset = FVector::ZeroVector;
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.GridSize = EPCGHiGenGrid::Grid8;
	Config.BoundsCenter = Offset + FVector(400.0, 400.0, 0.0);

	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset);
	UPCGNode* CullNode = ConfigureHierarchicalPointGraph(Fixture, Config.BoundsCenter);
	Fixture.Start();

	return CheckHierarchicalLifecycle(*this, Fixture, CullNode, Offset);
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRuntimeGenHiGenShiftedTest, FPCGTestBaseClass, "Plugins.PCG.RuntimeGeneration.HiGen.Shifted", PCGTestsCommon::TestFlags)

bool FPCGRuntimeGenHiGenShiftedTest::RunTest(const FString&)
{
	const FVector Offset = FVector(10000.0, -10000.0, 0.0);
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.GridSize = EPCGHiGenGrid::Grid8;
	Config.BoundsCenter = Offset + FVector(400.0, 400.0, 0.0);

	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset);
	UPCGNode* CullNode = ConfigureHierarchicalPointGraph(Fixture, Config.BoundsCenter);
	Fixture.Start();

	return CheckHierarchicalLifecycle(*this, Fixture, CullNode, Offset);
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRuntimeGenHiGenActorComponentlessUnshiftedTest, FPCGTestBaseClass, "Plugins.PCG.RuntimeGeneration.HiGen.ActorComponentlessUnshifted", PCGTestsCommon::TestFlags)

bool FPCGRuntimeGenHiGenActorComponentlessUnshiftedTest::RunTest(const FString&)
{
	const FVector Offset = FVector::ZeroVector;
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.GridSize = EPCGHiGenGrid::Grid8;
	Config.BoundsCenter = Offset + FVector(400.0, 400.0, 0.0);

	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset);
	EnableActorComponentlessGeneration(Fixture);
	UPCGNode* CullNode = ConfigureHierarchicalPointGraph(Fixture, Config.BoundsCenter);
	Fixture.Start();

	return CheckHierarchicalLifecycle(*this, Fixture, CullNode, Offset);
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRuntimeGenHiGenActorComponentlessShiftedTest, FPCGTestBaseClass, "Plugins.PCG.RuntimeGeneration.HiGen.ActorComponentlessShifted", PCGTestsCommon::TestFlags)

bool FPCGRuntimeGenHiGenActorComponentlessShiftedTest::RunTest(const FString&)
{
	const FVector Offset = FVector(10000.0, -10000.0, 0.0);
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.GridSize = EPCGHiGenGrid::Grid8;
	Config.BoundsCenter = Offset + FVector(400.0, 400.0, 0.0);

	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset);
	EnableActorComponentlessGeneration(Fixture);
	UPCGNode* CullNode = ConfigureHierarchicalPointGraph(Fixture, Config.BoundsCenter);
	Fixture.Start();

	return CheckHierarchicalLifecycle(*this, Fixture, CullNode, Offset);
}

#endif // PCG_PROFILING_ENABLED

#endif // WITH_EDITOR
