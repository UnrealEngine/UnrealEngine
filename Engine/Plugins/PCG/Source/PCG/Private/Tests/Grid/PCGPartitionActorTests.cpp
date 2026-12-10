// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Grid/PCGGridDescriptor.h"
#include "Grid/PCGPartitionActor.h"
#include "Grid/PCGPartitionActorDesc.h"
#include "Helpers/PCGActorHelpers.h"
#include "PCGComponent.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSubsystem.h"
#include "Tests/PCGTestsCommon.h"
#include "Tests/Grid/PCGPartitionedComponentTestClasses.h"
#include "Tests/RuntimeGen/PCGRuntimeGenTestCommon.h"

#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Serialization/ArchiveCrc32.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/UnrealType.h"
#include "WorldPartition/ActorDescContainerInstance.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"

namespace
{
	class FPCGLegacyPartitionActorDesc : public FPCGPartitionActorDesc
	{
	protected:
		//~ Begin FWorldPartitionActorDesc interface
		virtual void Serialize(FArchive& Ar) override
		{
			FPartitionActorDesc::Serialize(Ar);
			bool bLegacyUse2DGrid = true;
			Ar << bLegacyUse2DGrid;

			Ar.SetCustomVersion(FFortniteMainBranchObjectVersion::GUID, FFortniteMainBranchObjectVersion::PCGPartitionActorDescGridOffset - 1, FName());
		}
		//~ End FWorldPartitionActorDesc interface
	};

	const TArray<FIntVector> TestCoords = { FIntVector(-1, -1, 0), FIntVector(-1, 0, 0), FIntVector(0, -1, 0), FIntVector(0, 0, 0) };

	bool CheckPartitionCells(FAutomationTestBase& Test, const FVector& Offset)
	{
		PCGTestsCommon::FRuntimeGenTestWorld Fixture;
		UPCGSubsystem* Subsystem = UPCGSubsystem::GetInstance(Fixture.World.Get());
		const FPCGGridDescriptor Descriptor = FPCGGridDescriptor().SetGridSize(20000).SetIs2DGrid(true).SetIsRuntime(true).SetGridOffset(Offset);

		for (const FIntVector& Coord : TestCoords)
		{
			APCGPartitionActor* Partition = Subsystem->FindOrCreatePCGPartitionActor(Descriptor, Coord);
			Test.TestNotNull(TEXT("Partition created"), Partition);
			if (Partition == nullptr)
			{
				return false;
			}

			const FVector ExpectedCenter = (FVector(Coord) + FVector(0.5)) * 20000.0 + Offset;
			Test.TestTrue(TEXT("Partition location includes offset"), Partition->GetActorLocation().Equals(ExpectedCenter));
			Test.TestEqual(TEXT("Partition lookup"), Subsystem->GetRegisteredPCGPartitionActor(Descriptor, Coord), Partition);
			Test.TestEqual(TEXT("Partition coordinate round-trip"), Partition->GetGridCoord(), Coord);
		}

		return true;
	}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionCellCoordTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.CellCoordMath", PCGTestsCommon::TestFlags)

bool FPCGPartitionCellCoordTest::RunTest(const FString& Parameters)
{
	constexpr uint32 GridSize = 20000;
	for (const FVector& Offset : { FVector::ZeroVector, FVector(10000.0, -10000.0, 300.0) })
	{
		FPCGGridDescriptor Descriptor = FPCGGridDescriptor().SetGridSize(GridSize).SetGridOffset(Offset);

		for (bool bUse2DGrid : { false, true })
		{
			Descriptor.SetIs2DGrid(bUse2DGrid);

			for (const FIntVector& Coord : TestCoords)
			{
				const FVector ExpectedCenter = (FVector(Coord) + FVector(0.5)) * GridSize + Offset;
				TestEqual(TEXT("Cell coordinates"), UPCGActorHelpers::GetCellCoord(ExpectedCenter, Descriptor), Coord);
				TestTrue(TEXT("Cell center"), UPCGActorHelpers::GetCellCenter(ExpectedCenter, Descriptor).Equals(ExpectedCenter));
			}
		}

		Descriptor.SetIs2DGrid(false);

		TestEqual(TEXT("Lower side of translated boundary"), UPCGActorHelpers::GetCellCoord(Offset - FVector(1.0), Descriptor), FIntVector(-1));
		TestEqual(TEXT("Translated boundary"), UPCGActorHelpers::GetCellCoord(Offset, Descriptor), FIntVector::ZeroValue);
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionBasicGridTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.BasicGrid", PCGTestsCommon::TestFlags)

bool FPCGPartitionBasicGridTest::RunTest(const FString& Parameters)
{
	return CheckPartitionCells(*this, FVector::ZeroVector);
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionOffsetGridTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.OffsetGrid", PCGTestsCommon::TestFlags)

bool FPCGPartitionOffsetGridTest::RunTest(const FString& Parameters)
{
	return CheckPartitionCells(*this, FVector(10000.0, 10000.0, 0.0));
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionComponentDescriptorTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.ComponentDescriptor", PCGTestsCommon::TestFlags)

bool FPCGPartitionComponentDescriptorTest::RunTest(const FString& Parameters)
{
	PCGTestsCommon::FRuntimeGenTestWorld Fixture;
	Fixture.Component->SetGraph(Fixture.Graph.Get());
	const FPCGGridDescriptor Original = Fixture.Component->GetGridDescriptor(20000);
	const FVector Offset(10000.0, 10000.0, 0.0);
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset);
	const FPCGGridDescriptor Shifted = Fixture.Component->GetGridDescriptor(20000);

	TestEqual(TEXT("Component offset reaches descriptor"), Shifted.GetGridOffset(), Offset);
	TestTrue(TEXT("Offset distinguishes descriptors"), Original != Shifted);
	TestNotEqual(TEXT("Offset distinguishes hashes"), GetTypeHash(Original), GetTypeHash(Shifted));
	TestNotEqual(TEXT("Offset distinguishes partition names"), Original.GetPartitionActorName(FIntVector::ZeroValue), Shifted.GetPartitionActorName(FIntVector::ZeroValue));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionCellCoverageTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.CellCoverage", PCGTestsCommon::TestFlags)

bool FPCGPartitionCellCoverageTest::RunTest(const FString& Parameters)
{
	PCGTestsCommon::FRuntimeGenTestWorld Fixture;
	Fixture.Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;
	Fixture.Component->SetGraph(Fixture.Graph.Get());

	const FVector Offset(10000.0, 10000.0, 300.0);
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset);
	const FBox Bounds(FVector(-5000.0, -5000.0, 300.0), FVector(15000.0, 15000.0, 20300.0));

	// Non-runtime partitions must already exist when a game world is loaded.
	const FPCGGridDescriptor Descriptor = Fixture.Component->GetGridDescriptor(20000);

	for (const FIntVector& Coord : TestCoords)
	{
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient;
		const FVector Center = (FVector(Coord) + FVector(0.5)) * 20000.0 + Offset;
		APCGPartitionActor* Partition = Fixture.World->SpawnActor<APCGPartitionActor>(Center, FRotator::ZeroRotator, SpawnParameters);
		TestNotNull("Pre-existing partition", Partition);

		if (Partition == nullptr)
		{
			return false;
		}

		Partition->PostCreation(Descriptor);
	}

	PCGHiGenGrid::FSizeArray GridSizes;
	GridSizes.Add(20000);
	TArray<FIntVector> Visited;
	UPCGSubsystem::GetInstance(Fixture.World.Get())->ForAllOverlappingCells(Fixture.Component.Get(), Bounds, GridSizes, true, {},
		[this, &Visited, &Bounds, &Offset](APCGPartitionActor* Partition, const FBox& IntersectedBounds)
		{
			const FIntVector Coord = Partition->GetGridCoord();
			Visited.Add(Coord);
			const FVector CellMin = FVector(Coord) * 20000.0 + Offset;
			const FBox Expected = Bounds.Overlap(FBox(CellMin, CellMin + FVector(20000.0)));
			TestTrue(TEXT("Intersection minimum includes offset"), IntersectedBounds.Min.Equals(Expected.Min));
			TestTrue(TEXT("Intersection maximum includes offset"), IntersectedBounds.Max.Equals(Expected.Max));
			return InvalidPCGTaskId;
		});

	TestEqual(TEXT("Four cells overlap"), Visited.Num(), 4);

	for (const FIntVector& Coord : TestCoords)
	{
		TestTrue(TEXT("Expected cell visited"), Visited.Contains(Coord));
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionActorDescriptorRoundTripTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.ActorDescriptorRoundTrip", PCGTestsCommon::TestFlags)

bool FPCGPartitionActorDescriptorRoundTripTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorld Fixture;
	UActorDescContainerInstance* Container = NewObject<UActorDescContainerInstance>(Fixture.World.Get());

	for (bool bUse2DGrid : { false, true })
	{
		for (const FVector& Offset : { FVector::ZeroVector, FVector(10000.25, -10000.5, 1234.75) })
		{
			const FPCGGridDescriptor GridDescriptor = FPCGGridDescriptor().SetGridSize(400).SetIs2DGrid(bUse2DGrid).SetGridOffset(Offset);
			const FIntVector Coord(-2, 3, bUse2DGrid ? 0 : -4);
			const FVector CellMin = FVector(Coord) * 400.0 + Offset;
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.ObjectFlags = RF_Transient;
			APCGPartitionActor* Partition = Fixture.World->SpawnActor<APCGPartitionActor>(CellMin + FVector(200.0), FRotator::ZeroRotator, SpawnParameters);
			TestNotNull("Partition actor", Partition);

			if (Partition == nullptr)
			{
				return false;
			}

			Partition->PostCreation(GridDescriptor);
			TUniquePtr<FWorldPartitionActorDesc> ActorDesc = Partition->CreateActorDesc();
			TestNotNull("Actor descriptor", ActorDesc.Get());

			if (ActorDesc == nullptr)
			{
				return false;
			}

			FPCGPartitionActorDesc* PCGDesc = static_cast<FPCGPartitionActorDesc*>(ActorDesc.Get());
			FWorldPartitionActorDescInstance Instance(Container, PCGDesc);
			TestTrue("Descriptor matches loaded actor grid", PCGDesc->GetGridDescriptor(&Instance) == Partition->GetGridDescriptor());
			TestEqual("Descriptor coordinates match loaded actor", PCGDesc->GetGridCoord(), Partition->GetGridCoord());
			TestTrue("Descriptor editor bounds include offset", PCGDesc->GetEditorBounds().Equals(FBox(CellMin, CellMin + FVector(400.0))));

			FWorldPartitionActorDescInitData InitData;
			InitData.SetNativeClass(APCGPartitionActor::StaticClass()).SetPackageName(Partition->GetPackage()->GetFName()).SetActorPath(FSoftObjectPath(Partition));
			ActorDesc->SerializeTo(InitData.GetSerializedData());

			// Reconstruct solely from metadata, as World Partition does for an unloaded actor.
			FPCGPartitionActorDesc Restored;
			static_cast<FWorldPartitionActorDesc&>(Restored).Init(InitData);
			Restored.UpdateActorToWorld();
			FWorldPartitionActorDescInstance RestoredInstance(Container, &Restored);
			TestTrue("Serialized descriptor retains grid identity", Restored.GetGridDescriptor(&RestoredInstance) == GridDescriptor);
			TestEqual("Serialized descriptor retains coordinates", Restored.GetGridCoord(), Coord);
			TestTrue("Serialized descriptor retains editor bounds", Restored.GetEditorBounds().Equals(PCGDesc->GetEditorBounds()));
			TestTrue("Serialized descriptor compares equal", ActorDesc->Equals(&Restored));
		}
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionActorLegacyDescriptorTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.ActorDescriptorLegacy", PCGTestsCommon::TestFlags)

bool FPCGPartitionActorLegacyDescriptorTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorld Fixture;
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	APCGPartitionActor* Partition = Fixture.World->SpawnActor<APCGPartitionActor>(FVector(-200.0, 600.0, 200.0), FRotator::ZeroRotator, SpawnParameters);
	TestNotNull("Legacy partition actor", Partition);

	if (Partition == nullptr)
	{
		return false;
	}

	const FPCGGridDescriptor GridDescriptor = FPCGGridDescriptor().SetGridSize(400).SetIs2DGrid(true);
	Partition->PostCreation(GridDescriptor);
	FPCGLegacyPartitionActorDesc Legacy;
	static_cast<FWorldPartitionActorDesc&>(Legacy).Init(Partition);

	FWorldPartitionActorDescInitData InitData;
	InitData.SetNativeClass(APCGPartitionActor::StaticClass()).SetPackageName(Partition->GetPackage()->GetFName()).SetActorPath(FSoftObjectPath(Partition));
	Legacy.SerializeTo(InitData.GetSerializedData());

	FPCGPartitionActorDesc Restored;
	static_cast<FWorldPartitionActorDesc&>(Restored).Init(InitData);
	Restored.UpdateActorToWorld();
	UActorDescContainerInstance* Container = NewObject<UActorDescContainerInstance>(Fixture.World.Get());
	FWorldPartitionActorDescInstance Instance(Container, &Restored);
	TestTrue("Descriptor without an offset loads as the unshifted grid", Restored.GetGridDescriptor(&Instance) == GridDescriptor);
	TestEqual("Legacy coordinates are retained", Restored.GetGridCoord(), FIntVector(-1, 1, 0));
	TestTrue("Legacy editor bounds are retained", Restored.GetEditorBounds().Equals(Legacy.GetEditorBounds()));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionActorEmptyTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.ActorEmpty", PCGTestsCommon::TestFlags)

bool FPCGPartitionActorEmptyTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.bCreateEditorWorld = true;
	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	Fixture.Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;
	Fixture.Component->SetGraph(Fixture.Graph.Get());

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	APCGPartitionActor* Partition = Fixture.World->SpawnActor<APCGPartitionActor>(SpawnParameters);
	TestNotNull("Partition actor", Partition);

	if (Partition == nullptr)
	{
		return false;
	}

	Partition->PostCreation(Fixture.Component->GetGridDescriptor(400));
	TestTrue("New partition is empty without any original mapping", Partition->IsEmpty());

	Partition->AddGraphInstance(Fixture.Component.Get());
	TestTrue("Partition has an active graph instance", Partition->HasGraphInstances());
	TestFalse("Active graph instance prevents deletion", Partition->IsEmpty());

	TestTrue("Removing the last ordinary graph instance allows deletion", Partition->RemoveGraphInstance(Fixture.Component.Get()));
	TestTrue("Partition is empty after removing its last graph instance", Partition->IsEmpty());

	Partition->AddGraphInstance(Fixture.Component.Get());
	UPCGComponentBase* Local = Partition->GetLocalComponentBase(Fixture.Component.Get());
	TestNotNull("Preview local component", Local);

	if (Local == nullptr)
	{
		return false;
	}

	Local->SetEditingMode(EPCGEditorDirtyMode::Preview, EPCGEditorDirtyMode::LoadAsPreview);
	TestFalse("Removing a saved preview instance prevents deletion", Partition->RemoveGraphInstance(Fixture.Component.Get()));
	TestFalse("Retained preview component has no active graph instance", Partition->HasGraphInstances());
	TestFalse("Retained preview component keeps the partition nonempty", Partition->IsEmpty());
	TestTrue("Saved preview component remains alive", IsValid(Local));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSerializedPartitionOffsetCleanupTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.SerializedOffsetCleanup", PCGTestsCommon::TestFlags)

bool FPCGSerializedPartitionOffsetCleanupTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.bCreateEditorWorld = true;
	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	Fixture.Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;

	TArray<FTransform> Points = { FTransform(FVector(-50.0, -50.0, 0.0)), FTransform(FVector(50.0, 50.0, 0.0)) };
	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Fixture.Graph.Get(), Points);
	Fixture.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, Fixture.Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
	Fixture.Start();
	Fixture.Component->GenerateLocal(/*bForce=*/true);

	for (int32 AdjustmentIndex = 0; AdjustmentIndex < 3; ++AdjustmentIndex)
	{
		const FVector Offset(AdjustmentIndex * 10.0, 0.0, 0.0);

		if (AdjustmentIndex > 0)
		{
			PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset, /*bNotifyChange=*/true);
		}

		if (!Fixture.TickUntil(*this, TEXT("offline generation on the current grid"), [&Fixture, Offset]()
			{
				const TArray<UPCGComponent*> Locals = Fixture.GetLocalComponents();

				if (!Fixture.Component->bGenerated || Fixture.Component->IsGenerating() || Locals.Num() != 4)
				{
					return false;
				}

				for (const UPCGComponent* Local : Locals)
				{
					if (!Local->bGenerated || Local->IsGenerating() || Local->GetGridDescriptor(400).GetGridOffset() != Offset)
					{
						return false;
					}
				}

				return true;
			}))
		{
			return false;
		}

		int32 PartitionCount = 0;
		int32 UnusedPartitionCount = 0;

		for (TActorIterator<APCGPartitionActor> It(Fixture.World.Get()); It; ++It)
		{
			TestFalse("Offline partitions use the serialized actor path", It->IsRuntimeGenerated());
			++PartitionCount;
			UnusedPartitionCount += It->HasGraphInstances() ? 0 : 1;
		}

		TestEqual(FString::Printf(TEXT("Adjustment %d leaves no unused serialized partitions"), AdjustmentIndex), UnusedPartitionCount, 0);
		TestEqual(FString::Printf(TEXT("Adjustment %d retains only four active partitions"), AdjustmentIndex), PartitionCount, 4);
	}

	return true;
}

// With automatic regeneration disabled, an offset property edit must retain its pending grid change through re-registration.
// Explicit generation must consume that change and generate on the new grid; this catches rejecting refresh before recording the grid change.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionOffsetManualGenerationTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.OffsetManualGeneration", PCGTestsCommon::TestFlags)

bool FPCGPartitionOffsetManualGenerationTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.bCreateEditorWorld = true;
	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	AActor* Owner = Fixture.Component->GetOwner();
	TestNotNull("Component owner", Owner);

	if (Owner == nullptr)
	{
		return false;
	}

	Fixture.Component->DestroyComponent();
	UPCGPartitionedComponentTestDerivedLegacy* Component = NewObject<UPCGPartitionedComponentTestDerivedLegacy>(Owner, NAME_None, RF_Transient);
	TestNotNull("Test component", Component);

	if (Component == nullptr)
	{
		return false;
	}

	Fixture.Component = Component;
	Owner->AddInstanceComponent(Component);
	Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;

	TArray<FTransform> Points = { FTransform(FVector(-50.0, -50.0, 0.0)), FTransform(FVector(50.0, 50.0, 0.0)) };
	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Fixture.Graph.Get(), Points);
	TestNotNull("Points node", PointsNode);

	if (PointsNode == nullptr)
	{
		return false;
	}

	Fixture.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, Fixture.Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
	Fixture.Start();
	Component->SetIsPartitioned(true);
	Component->GenerateLocal(/*bForce=*/true);

	const auto IsGeneratedOnOffset = [&Fixture, Component](const FVector& Offset)
	{
		const TArray<UPCGComponent*> Locals = Fixture.GetLocalComponents();
		if (!Component->bGenerated || Component->IsGenerating() || Component->IsRefreshInProgress() || Locals.Num() != 4)
		{
			return false;
		}

		for (const UPCGComponent* Local : Locals)
		{
			if (Local == nullptr || !Local->bGenerated || Local->IsGenerating() || Local->GetGridDescriptor(400).GetGridOffset() != Offset)
			{
				return false;
			}
		}

		return true;
	};

	if (!Fixture.TickUntil(*this, TEXT("initial partitioned generation"), [&IsGeneratedOnOffset]() { return IsGeneratedOnOffset(FVector::ZeroVector); }))
	{
		return false;
	}

	Component->bRegenerateInEditor = false;
	const FVector Offset(35.0, 0.0, 0.0);
	PCGTestsCommon::SetComponentGridCellOffset(Component, Offset, /*bNotifyChange=*/true);
	TestTrue("Rejected automatic refresh retains the grid change", Component->HasPendingGenerationGridChange());
	TestFalse("Offset edit does not schedule automatic refresh", Component->IsRefreshInProgress());

	// Exercise the same-instance registration cycle without Blueprint reconstruction replacing the probe.
	Component->UnregisterComponent();
	Component->RegisterComponent();
	TestFalse("Registration does not schedule automatic refresh", Component->IsRefreshInProgress());
	TestTrue("Grid change survives registration until manual generation", Component->HasPendingGenerationGridChange());

	Component->GenerateLocal(/*bForce=*/true);
	TestFalse("Manual generation consumes the pending grid change", Component->HasPendingGenerationGridChange());

	if (!Fixture.TickUntil(*this, TEXT("manual generation on the new grid"), [&IsGeneratedOnOffset, Offset]() { return IsGeneratedOnOffset(Offset); }))
	{
		return false;
	}

	int32 PartitionCount = 0;

	for (TActorIterator<APCGPartitionActor> It(Fixture.World.Get()); It; ++It)
	{
		++PartitionCount;
		TestEqual("Remaining partition uses the new offset", It->GetGridDescriptor().GetGridOffset(), Offset);
		TestTrue("Remaining partition has a graph instance", It->HasGraphInstances());
	}

	TestEqual("Old partitions were replaced", PartitionCount, 4);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionOffsetActorPropertyChangeTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.OffsetActorPropertyChange", PCGTestsCommon::TestFlags)

bool FPCGPartitionOffsetActorPropertyChangeTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.bCreateEditorWorld = true;
	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	Fixture.Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;

	TArray<FTransform> Points = { FTransform(FVector(-50.0, -50.0, 0.0)), FTransform(FVector(50.0, 50.0, 0.0)) };
	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Fixture.Graph.Get(), Points);
	TestNotNull("Points node", PointsNode);

	if (PointsNode == nullptr)
	{
		return false;
	}

	Fixture.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, Fixture.Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
	Fixture.Start();
	Fixture.Component->GenerateLocal(/*bForce=*/true);

	const auto IsGeneratedOnOffset = [&Fixture](const FVector& Offset)
	{
		const TArray<UPCGComponent*> Locals = Fixture.GetLocalComponents();

		if (!Fixture.Component->bGenerated || Fixture.Component->IsGenerating() || Fixture.Component->IsRefreshInProgress() || Locals.Num() != 4)
		{
			return false;
		}

		for (const UPCGComponent* Local : Locals)
		{
			if (Local == nullptr || !Local->bGenerated || Local->IsGenerating() || Local->GetGridDescriptor(400).GetGridOffset() != Offset)
			{
				return false;
			}
		}

		return true;
	};

	if (!Fixture.TickUntil(*this, TEXT("initial partitioned generation"), [&IsGeneratedOnOffset]() { return IsGeneratedOnOffset(FVector::ZeroVector); }))
	{
		return false;
	}

	FProperty* Property = FindFProperty<FProperty>(UPCGComponent::StaticClass(), GET_MEMBER_NAME_CHECKED(UPCGComponent, GridCellOffset));
	TestNotNull("Grid offset property", Property);

	if (Property == nullptr)
	{
		return false;
	}

	AActor* Owner = Fixture.Component->GetOwner();
	TestNotNull("Component owner", Owner);

	if (Owner == nullptr)
	{
		return false;
	}

	const FVector Offset(35.0, 0.0, 0.0);
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), Offset, /*bNotifyChange=*/true);

	// The actor Details panel also notifies the owner, which re-registers components before the queued refresh can execute.
	FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
	Owner->PostEditChangeProperty(Event);

	if (!Fixture.TickUntil(*this, TEXT("partitioned regeneration after the actor property notification"), [&IsGeneratedOnOffset, &Offset]()
		{
			return IsGeneratedOnOffset(Offset);
		}))
	{
		return false;
	}

	int32 PartitionCount = 0;

	for (TActorIterator<APCGPartitionActor> It(Fixture.World.Get()); It; ++It)
	{
		++PartitionCount;
		TestEqual("Remaining partition uses the new offset", It->GetGridDescriptor().GetGridOffset(), Offset);
		TestTrue("Remaining partition has a graph instance", It->HasGraphInstances());
	}

	TestEqual("Old partitions were replaced", PartitionCount, 4);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSerializedPartitionSharedOffsetCleanupTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.SerializedSharedOffsetCleanup", PCGTestsCommon::TestFlags)

bool FPCGSerializedPartitionSharedOffsetCleanupTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.bCreateEditorWorld = true;
	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	Fixture.Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;

	TArray<FTransform> Points = { FTransform(FVector(-50.0, -50.0, 0.0)), FTransform(FVector(50.0, 50.0, 0.0)) };
	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Fixture.Graph.Get(), Points);
	Fixture.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, Fixture.Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	AActor* Owner = Fixture.World->SpawnActor<AActor>(SpawnParameters);
	TestNotNull("Second component owner", Owner);

	if (Owner == nullptr)
	{
		return false;
	}

	UBoxComponent* Bounds = NewObject<UBoxComponent>(Owner, NAME_None, RF_Transient);
	Bounds->SetBoxExtent(FVector(100.0));
	Owner->SetRootComponent(Bounds);
	Owner->AddInstanceComponent(Bounds);
	Bounds->RegisterComponent();

	UPCGComponent* OtherComponent = NewObject<UPCGComponent>(Owner, NAME_None, RF_Transient, Fixture.Component.Get());
	Owner->AddInstanceComponent(OtherComponent);
	OtherComponent->SetGraph(Fixture.Graph.Get());
	Fixture.Component->bOnlyTrackItself = true;
	OtherComponent->bOnlyTrackItself = true;
	OtherComponent->RegisterComponent();
	Fixture.Start();

	// Deliver graph setup notifications before explicitly generating either component.
	Fixture.Tick();
	Fixture.Component->GenerateLocal(/*bForce=*/true);

	if (!Fixture.TickUntil(*this, TEXT("first component generating the shared grid"), [&Fixture]()
		{
			return Fixture.Component->bGenerated && !Fixture.Component->IsGenerating() && !Fixture.Component->IsRefreshInProgress()
				&& Fixture.GetLocalComponents().Num() == 4;
		}))
	{
		return false;
	}

	OtherComponent->GenerateLocal(/*bForce=*/true);

	const FPCGGridDescriptor OriginalDescriptor = Fixture.Component->GetGridDescriptor(400);

	// Keep the old grid while one component uses it, then retire it when the last component moves. Finally recreate it before GC.
	for (int32 Step = 0; Step < 5; ++Step)
	{


		if (Step == 1)
		{
			PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), FVector(10.0, 0.0, 0.0), /*bNotifyChange=*/true);
		}
		else if (Step == 2)
		{
			PCGTestsCommon::SetComponentGridCellOffset(OtherComponent, FVector(10.0, 0.0, 0.0), /*bNotifyChange=*/true);
		}
		else if (Step == 3)
		{
			PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), FVector::ZeroVector, /*bNotifyChange=*/true);
		}
		else if (Step == 4)
		{
			PCGTestsCommon::SetComponentGridCellOffset(OtherComponent, FVector::ZeroVector, /*bNotifyChange=*/true);
		}

		if (!Fixture.TickUntil(*this, TEXT("both offline components generating on their current grids"), [&Fixture, OtherComponent]()
			{
				for (UPCGComponent* Component : { Fixture.Component.Get(), OtherComponent })
				{
					const TSet<TObjectPtr<APCGPartitionActor>> Partitions = UPCGSubsystem::GetInstance(Fixture.World.Get())->GetPCGComponentPartitionActorMappings(Component);

					if (!Component->bGenerated || Component->IsGenerating() || Component->IsRefreshInProgress() || Partitions.Num() != 4)
					{
						return false;
					}

					for (APCGPartitionActor* Partition : Partitions)
					{
						const UPCGComponentBase* Local = Partition->GetLocalComponentBase(Component);

						if (!Local || !Local->bGenerated || Local->IsGenerating() || Partition->GetGridDescriptor() != Component->GetGridDescriptor(400))
						{
							return false;
						}
					}
				}

				return true;
			}))
		{
			return false;
		}

		int32 PartitionCount = 0;

		for (TActorIterator<APCGPartitionActor> It(Fixture.World.Get()); It; ++It)
		{
			++PartitionCount;
			TestTrue("Every remaining partition has a graph instance", It->HasGraphInstances());

			if (Step == 1 && It->GetGridDescriptor() == OriginalDescriptor)
			{
				TestNotNull("The other component retains its original partition", It->GetLocalComponentBase(OtherComponent));
				TestNull("The moved component no longer uses the original partition", It->GetLocalComponentBase(Fixture.Component.Get()));
			}
		}

		TestEqual("Only the grids still in use remain", PartitionCount, (Step == 1 || Step == 3) ? 8 : 4);
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSerializedPartitionPreviewOffsetCleanupTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.SerializedPreviewOffsetCleanup", PCGTestsCommon::TestFlags)

bool FPCGSerializedPartitionPreviewOffsetCleanupTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.bCreateEditorWorld = true;
	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	Fixture.Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;

	TArray<FTransform> Points = { FTransform(FVector(-50.0, -50.0, 0.0)), FTransform(FVector(50.0, 50.0, 0.0)) };
	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Fixture.Graph.Get(), Points);
	Fixture.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, Fixture.Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
	Fixture.Start();
	Fixture.Component->GenerateLocal(/*bForce=*/true);

	if (!Fixture.TickUntil(*this, TEXT("offline generation before entering preview"), [&Fixture]()
		{
			return Fixture.Component->bGenerated && !Fixture.Component->IsGenerating() && Fixture.GetLocalComponents().Num() == 4;
		}))
	{
		return false;
	}

	TArray<TWeakObjectPtr<APCGPartitionActor>> OriginalPartitions;
	TArray<TWeakObjectPtr<UPCGComponent>> RetainedLocals;

	for (UPCGComponent* Local : Fixture.GetLocalComponents())
	{
		Local->SetEditingMode(EPCGEditorDirtyMode::Preview, EPCGEditorDirtyMode::LoadAsPreview);
		OriginalPartitions.Add(CastChecked<APCGPartitionActor>(Local->GetOwner()));
		RetainedLocals.Add(Local);
	}

	Fixture.Component->SetEditingMode(EPCGEditorDirtyMode::Preview, EPCGEditorDirtyMode::LoadAsPreview);
	PCGTestsCommon::SetComponentGridCellOffset(Fixture.Component.Get(), FVector(10.0, 0.0, 0.0), /*bNotifyChange=*/true);

	if (!Fixture.TickUntil(*this, TEXT("preview generation on the shifted grid"), [&Fixture]()
		{
			const TArray<UPCGComponent*> Locals = Fixture.GetLocalComponents();
			if (Locals.Num() != 4 || !Fixture.Component->bGenerated || Fixture.Component->IsGenerating() || Fixture.Component->IsRefreshInProgress())
			{
				return false;
			}

			for (const UPCGComponent* Local : Locals)
			{
				if (Local == nullptr || !Local->bGenerated || Local->IsGenerating() || Local->IsRefreshInProgress()
					|| Local->GetGridDescriptor(400).GetGridOffset() != FVector(10.0, 0.0, 0.0))
				{
					return false;
				}
			}

			return true;
		}))
	{
		return false;
	}

	for (const TWeakObjectPtr<APCGPartitionActor>& Partition : OriginalPartitions)
	{
		TestTrue("Partition retaining saved preview data survives", Partition.IsValid());
		APCGPartitionActor* RetainedPartition = Partition.Get();

		if (RetainedPartition == nullptr)
		{
			return false;
		}

		TestFalse("Saved preview partition has no active graph instances", RetainedPartition->HasGraphInstances());
		TestFalse("Saved preview partition is not empty", RetainedPartition->IsEmpty());
	}

	for (const TWeakObjectPtr<UPCGComponent>& Local : RetainedLocals)
	{
		TestTrue("Saved local component survives preview grid change", Local.IsValid());
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionRuntimeGridDescriptorTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.RuntimeGridDescriptor", PCGTestsCommon::TestFlags)

bool FPCGPartitionRuntimeGridDescriptorTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.bCreateEditorWorld = true;
	Config.bCreateWorldPartition = true;
	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	TestTrue("Test world has World Partition", Fixture.World->IsPartitionedWorld());
	Fixture.Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;
	Fixture.Component->SetGraph(Fixture.Graph.Get());
	AActor* Owner = Fixture.Component->GetOwner();
	TestNotNull("Source actor", Owner);

	if (Owner == nullptr)
	{
		return false;
	}

	const FPCGGridDescriptor DefaultDescriptor = Fixture.Component->GetGridDescriptor(400);
	TestTrue("Default target remains None", DefaultDescriptor.GetRuntimeGrid().IsNone());
	TestEqual("Default partition name is unchanged", DefaultDescriptor.GetPartitionActorName(FIntVector::ZeroValue), FString(TEXT("PCGPartitionGridActor_400_0_0")));
	TestEqual("Default runtime hash is unchanged", DefaultDescriptor.GetRuntimeHash(), 0u);

	TSet<FPCGGridDescriptor> Descriptors;
	Descriptors.Add(DefaultDescriptor);
	TSet<uint32> RuntimeHashes;
	UActorDescContainerInstance* Container = NewObject<UActorDescContainerInstance>(Fixture.World.Get());
	UPCGSubsystem* Subsystem = UPCGSubsystem::GetInstance(Fixture.World.Get());
	TestNotNull("PCG subsystem", Subsystem);

	if (Subsystem == nullptr)
	{
		return false;
	}

	for (FName RuntimeGrid : { FName("NearGrid"), FName("FarGrid") })
	{
		Owner->SetRuntimeGrid(RuntimeGrid);
		const FPCGGridDescriptor Descriptor = Fixture.Component->GetGridDescriptor(400);
		TestEqual("Source runtime grid reaches descriptor", Descriptor.GetRuntimeGrid(), RuntimeGrid);
		TestFalse("Each target has a distinct identity", Descriptors.Contains(Descriptor));
		Descriptors.Add(Descriptor);
		TestNotEqual("Grid-only targeting survives runtime hashing", Descriptor.GetRuntimeHash(), 0u);
		TestNotEqual("Grid targeting distinguishes partition names", Descriptor.GetPartitionActorName(FIntVector::ZeroValue), DefaultDescriptor.GetPartitionActorName(FIntVector::ZeroValue));

		const FPCGGridDescriptor LowercaseDescriptor = FPCGGridDescriptor().SetGridSize(400).SetRuntimeGrid(FName(*RuntimeGrid.ToString().ToLower()));
		TestTrue("Grid names compare without case", Descriptor == LowercaseDescriptor);
		TestEqual("Equal grid names have equal hashes", GetTypeHash(Descriptor), GetTypeHash(LowercaseDescriptor));
		TestEqual("Equal grid names have equal actor names", Descriptor.GetPartitionActorName(FIntVector::ZeroValue), LowercaseDescriptor.GetPartitionActorName(FIntVector::ZeroValue));

		APCGPartitionActor* Partition = Subsystem->FindOrCreatePCGPartitionActor(Descriptor, FIntVector::ZeroValue);
		TestNotNull("Partition actor", Partition);

		if (Partition == nullptr)
		{
			return false;
		}

		TestEqual("Partition inherits runtime grid", Partition->GetRuntimeGrid(), RuntimeGrid);
		TestTrue("Loaded actor retains descriptor", Partition->GetGridDescriptor() == Descriptor);
		TestEqual("Same target reuses its partition", Subsystem->FindOrCreatePCGPartitionActor(Descriptor, FIntVector::ZeroValue), Partition);

		TUniquePtr<FWorldPartitionActorDesc> ActorDesc = Partition->CreateActorDesc();
		TestNotNull("Actor descriptor", ActorDesc.Get());

		if (ActorDesc == nullptr)
		{
			return false;
		}

		FWorldPartitionActorDescInitData InitData;
		InitData.SetNativeClass(APCGPartitionActor::StaticClass()).SetPackageName(Partition->GetPackage()->GetFName()).SetActorPath(FSoftObjectPath(Partition));
		ActorDesc->SerializeTo(InitData.GetSerializedData());
		FPCGPartitionActorDesc Restored;
		static_cast<FWorldPartitionActorDesc&>(Restored).Init(InitData);
		FWorldPartitionActorDescInstance Instance(Container, &Restored);
		TestTrue("Unloaded actor metadata retains runtime grid identity", Restored.GetGridDescriptor(&Instance) == Descriptor);

		// Exercise the descriptor paths used after editor-only targeting fields are stripped from cooked actors.
		TArray<uint8> ComponentData;
		FObjectWriter Writer(Fixture.Component.Get(), ComponentData, false, false, true, PPF_DuplicateForPIE);
		Fixture.World->WorldType = EWorldType::PIE;
		const FPCGGridDescriptor RuntimeDescriptor = Fixture.Component->GetGridDescriptor(400);
		TestTrue("PIE component and partition identities match", RuntimeDescriptor == Partition->GetGridDescriptor());
		TestEqual("PIE component and partition hashes match", GetTypeHash(RuntimeDescriptor), GetTypeHash(Partition->GetGridDescriptor()));
		TestFalse("Different runtime targets remain separate in PIE", RuntimeHashes.Contains(GetTypeHash(RuntimeDescriptor)));
		RuntimeHashes.Add(GetTypeHash(RuntimeDescriptor));
		Fixture.World->WorldType = EWorldType::Editor;
	}

	Fixture.Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateAtRuntime;
	const FPCGGridDescriptor RuntimeGeneratedDescriptor = Fixture.Component->GetGridDescriptor(400);
	TestTrue("Runtime generation remains managed by PCG", RuntimeGeneratedDescriptor.IsRuntime());
	TestTrue("Runtime generation ignores source WP grid", RuntimeGeneratedDescriptor.GetRuntimeGrid().IsNone());
	TestEqual("Runtime generation has no WP targeting hash", RuntimeGeneratedDescriptor.GetRuntimeHash(), 0u);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionRuntimeGridChangeTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.RuntimeGridChange", PCGTestsCommon::TestFlags)

bool FPCGPartitionRuntimeGridChangeTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.bCreateEditorWorld = true;
	Config.bCreateWorldPartition = true;
	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	TestTrue("Test world has World Partition", Fixture.World->IsPartitionedWorld());
	Fixture.Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;
	Fixture.Component->bOnlyTrackItself = true;
	TArray<FTransform> Points = { FTransform(FVector(-50.0, -50.0, 0.0)), FTransform(FVector(50.0, 50.0, 0.0)) };
	UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Fixture.Graph.Get(), Points);
	TestNotNull("Points node", PointsNode);

	if (PointsNode == nullptr)
	{
		return false;
	}

	Fixture.Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, Fixture.Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
	Fixture.Start();
	Fixture.Component->GenerateLocal(/*bForce=*/true);

	const auto IsGeneratedOnGrid = [&Fixture](FName RuntimeGrid)
	{
		const TArray<UPCGComponent*> Locals = Fixture.GetLocalComponents();
		if (!Fixture.Component->bGenerated || Fixture.Component->IsGenerating() || Fixture.Component->IsRefreshInProgress() || Locals.Num() != 4)
		{
			return false;
		}

		for (const UPCGComponent* Local : Locals)
		{
			if (Local == nullptr)
			{
				return false;
			}

			const AActor* Partition = Local->GetOwner();
			if (Partition == nullptr)
			{
				return false;
			}

			if (!Local->bGenerated || Local->IsGenerating() || Partition->GetRuntimeGrid() != RuntimeGrid)
			{
				return false;
			}
		}

		return true;
	};

	if (!Fixture.TickUntil(*this, TEXT("generation on the default grid"), [&IsGeneratedOnGrid]() { return IsGeneratedOnGrid(NAME_None); }))
	{
		return false;
	}

	AActor* Owner = Fixture.Component->GetOwner();
	FProperty* Property = FindFProperty<FProperty>(AActor::StaticClass(), AActor::GetRuntimeGridPropertyName());
	TestNotNull("Source actor", Owner);
	TestNotNull("Runtime grid property", Property);

	if (Owner == nullptr || Property == nullptr)
	{
		return false;
	}

	for (FName RuntimeGrid : { FName("NearGrid"), FName("FarGrid"), FName() })
	{
		const bool bAutomaticRefresh = RuntimeGrid == FName("FarGrid");
		Fixture.Component->bRegenerateInEditor = bAutomaticRefresh;
		Owner->SetRuntimeGrid(RuntimeGrid);
		FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
		Owner->PostEditChangeProperty(Event);

		if (!bAutomaticRefresh)
		{
			// Manual generation must consume a grid change even when the editor declines automatic refresh.
			Fixture.Component->GenerateLocal(/*bForce=*/true);
		}

		if (!Fixture.TickUntil(*this, TEXT("generation on the changed runtime grid"), [&IsGeneratedOnGrid, RuntimeGrid]() { return IsGeneratedOnGrid(RuntimeGrid); }))
		{
			return false;
		}

		int32 PartitionCount = 0;
		for (TActorIterator<APCGPartitionActor> It(Fixture.World.Get()); It; ++It)
		{
			++PartitionCount;
			TestEqual("Only the current target remains", It->GetRuntimeGrid(), RuntimeGrid);
			TestTrue("Remaining partition has output", It->HasGraphInstances());
		}

		TestEqual("Obsolete partitions are retired", PartitionCount, 4);
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionRuntimeGridNonWPTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.RuntimeGridNonWP", PCGTestsCommon::TestFlags)

bool FPCGPartitionRuntimeGridNonWPTest::RunTest(const FString&)
{
	PCGTestsCommon::FRuntimeGenTestWorldConfig Config;
	Config.bCreateEditorWorld = true;
	PCGTestsCommon::FRuntimeGenTestWorld Fixture(Config);
	TestFalse("Test world is not partitioned", Fixture.World->IsPartitionedWorld());
	Fixture.Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;
	Fixture.Component->SetGraph(Fixture.Graph.Get());

	AActor* Owner = Fixture.Component->GetOwner();
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	AActor* OtherOwner = Fixture.World->SpawnActor<AActor>(SpawnParameters);
	UPCGSubsystem* Subsystem = UPCGSubsystem::GetInstance(Fixture.World.Get());
	TestNotNull("Source owner", Owner);
	TestNotNull("Other source owner", OtherOwner);
	TestNotNull("PCG subsystem", Subsystem);

	if (Owner == nullptr || OtherOwner == nullptr || Subsystem == nullptr)
	{
		return false;
	}

	UPCGComponent* OtherComponent = NewObject<UPCGComponent>(OtherOwner, NAME_None, RF_Transient, Fixture.Component.Get());
	OtherOwner->AddInstanceComponent(OtherComponent);
	OtherComponent->SetGraph(Fixture.Graph.Get());
	Owner->SetRuntimeGrid("NearGrid");
	OtherOwner->SetRuntimeGrid("FarGrid");
	const FPCGGridDescriptor DefaultDescriptor = FPCGGridDescriptor().SetGridSize(400);
	APCGPartitionActor* SharedPartition = Subsystem->FindOrCreatePCGPartitionActor(DefaultDescriptor, FIntVector::ZeroValue);
	TestNotNull("Default partition actor", SharedPartition);

	if (SharedPartition == nullptr)
	{
		return false;
	}

	for (UPCGComponent* Component : { Fixture.Component.Get(), OtherComponent })
	{
		const FPCGGridDescriptor Descriptor = Component->GetGridDescriptor(400);
		TestTrue("Source WP grid is ignored", Descriptor == DefaultDescriptor);
		TestEqual("Source WP grid does not change the hash", GetTypeHash(Descriptor), GetTypeHash(DefaultDescriptor));
		TestEqual("Source WP grid does not change the actor name", Descriptor.GetPartitionActorName(FIntVector::ZeroValue), DefaultDescriptor.GetPartitionActorName(FIntVector::ZeroValue));
		TestEqual("Different source grids reuse one PA", Subsystem->FindOrCreatePCGPartitionActor(Descriptor, FIntVector::ZeroValue), SharedPartition);
	}

	TestTrue("Created PA has no WP target", SharedPartition->GetRuntimeGrid().IsNone());
	SharedPartition->SetRuntimeGrid("StaleGrid");
	TestTrue("Stored PA grid is ignored outside WP", SharedPartition->GetGridDescriptor() == DefaultDescriptor);

	int32 PartitionCount = 0;
	for (TActorIterator<APCGPartitionActor> It(Fixture.World.Get()); It; ++It)
	{
		++PartitionCount;
	}

	TestEqual("Source grid assignments do not multiply PAs", PartitionCount, 1);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRuntimeGridHashBoundariesTest, FPCGTestBaseClass, "Plugins.PCG.Partitioning.RuntimeGridHashBoundaries", PCGTestsCommon::TestFlags)

bool FPCGRuntimeGridHashBoundariesTest::RunTest(const FString& Parameters)
{
	const TSoftObjectPtr<UDataLayerAsset> DataLayer(FSoftObjectPath(TEXT("/game/layers/foo.foo")));
	const TSoftObjectPtr<UHLODLayer> HLODLayer(FSoftObjectPath(TEXT("/game/layers/foo.foo")));
	const TArray<TSoftObjectPtr<UDataLayerAsset>> DataLayers = { DataLayer };
	const FPCGGridDescriptor LayerOnly = FPCGGridDescriptor().SetGridSize(20000).SetDataLayerAssets(DataLayers);
	const FPCGGridDescriptor GridOnly = FPCGGridDescriptor().SetGridSize(20000).SetRuntimeGrid("/game/layers/foo.foo");
	const FPCGGridDescriptor LayerAndGrid = FPCGGridDescriptor().SetGridSize(20000).SetDataLayerAssets(DataLayers).SetRuntimeGrid("NearGrid");
	const FPCGGridDescriptor HLODAndGrid = FPCGGridDescriptor().SetGridSize(20000).SetHLODLayer(HLODLayer).SetRuntimeGrid("NearGrid");

	TestNotEqual("Data-layer path and grid name have distinct hashes", GetTypeHash(LayerOnly), GetTypeHash(GridOnly));
	TestNotEqual("Data-layer path and grid name have distinct runtime hashes", LayerOnly.GetRuntimeHash(), GridOnly.GetRuntimeHash());
	TestNotEqual("Data-layer path and grid name have distinct actor names", LayerOnly.GetPartitionActorName(FIntVector::ZeroValue), GridOnly.GetPartitionActorName(FIntVector::ZeroValue));
	TestNotEqual("Data-layer and HLOD fields have distinct hashes with a grid", GetTypeHash(LayerAndGrid), GetTypeHash(HLODAndGrid));
	TestNotEqual("Data-layer and HLOD fields have distinct runtime hashes with a grid", LayerAndGrid.GetRuntimeHash(), HLODAndGrid.GetRuntimeHash());
	TestNotEqual("Data-layer and HLOD fields have distinct actor names with a grid", LayerAndGrid.GetPartitionActorName(FIntVector::ZeroValue), HLODAndGrid.GetPartitionActorName(FIntVector::ZeroValue));

	// Reproduce the established encoding to protect identities of existing partitions with no runtime grid.
	for (bool bHasDataLayer : { false, true })
	{
		for (bool bHasHLODLayer : { false, true })
		{
			FPCGGridDescriptor Descriptor = FPCGGridDescriptor().SetGridSize(20000);
			FArchiveCrc32 LegacyTargetHash;
			FArchiveCrc32 LegacyDescriptorHash;
			uint32 GridSize = 20000;
			bool bIs2DGrid = true;
			bool bIsRuntime = false;
			FVector GridOffset = FVector::ZeroVector;
			LegacyDescriptorHash << GridSize << bIs2DGrid << bIsRuntime << GridOffset;

			if (bHasDataLayer)
			{
				Descriptor.SetDataLayerAssets(DataLayers);
				FString Path = DataLayer.ToString();
				LegacyTargetHash << Path;
				LegacyDescriptorHash << Path;
			}

			if (bHasHLODLayer)
			{
				Descriptor.SetHLODLayer(HLODLayer);
				FString Path = HLODLayer.ToString();
				LegacyTargetHash << Path;
				LegacyDescriptorHash << Path;
			}

			const FString ExpectedName = LegacyTargetHash.GetCrc() == 0 ? TEXT("PCGPartitionGridActor_20000_0_0")
				: FString::Printf(TEXT("PCGPartitionGridActor_20000_0_0_%X"), LegacyTargetHash.GetCrc());
			TestEqual("None preserves descriptor hash", GetTypeHash(Descriptor), LegacyDescriptorHash.GetCrc());
			TestEqual("None preserves runtime hash", Descriptor.GetRuntimeHash(), bHasDataLayer ? LegacyTargetHash.GetCrc() : 0u);
			TestEqual("None preserves actor name", Descriptor.GetPartitionActorName(FIntVector::ZeroValue), ExpectedName);
		}
	}

	return true;
}

#endif // WITH_EDITOR
