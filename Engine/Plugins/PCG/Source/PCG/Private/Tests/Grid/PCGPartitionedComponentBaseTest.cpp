// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGCommon.h"
#include "PCGComponent.h"
#include "PCGComponentBase.h"
#include "PCGComponentLite.h"
#include "PCGContext.h"
#include "PCGData.h"
#include "PCGGraph.h"
#include "PCGManagedResource.h"
#include "PCGNode.h"
#include "PCGParamData.h"
#include "PCGSubsystem.h"
#include "PCGSubgraph.h"
#include "PCGVolumeLite.h"
#include "PCGWorldActor.h"
#include "Data/PCGSpatialData.h"
#include "Data/Registry/PCGGetDataFunctionRegistry.h"
#include "Components/PCGProceduralISMComponent.h"
#include "Components/PCGProceduralISKMComponent.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "Elements/PCGSkinnedMeshSpawner.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"
#include "Elements/PCGHiGenGridSize.h"
#include "Elements/PCGDataFromActor.h"
#include "Elements/PCGSpawnActor.h"
#include "Grid/PCGPartitionActor.h"
#include "Graph/PCGGraphPerExecutionCache.h"
#include "RuntimeGen/SchedulingPolicies/PCGSchedulingPolicyBase.h"
#include "Subsystems/IPCGBaseSubsystem.h"
#include "Tests/Grid/PCGPartitionedComponentTestClasses.h"
#include "Tests/PCGComponentTestCommon.h"
#include "Tests/PCGTestsCommon.h"

#include "ComponentInstanceDataCache.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "CoreGlobals.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Math/GenericOctree.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "HAL/IConsoleManager.h"
#include "PerQualityLevelProperties.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "StructUtils/PropertyBag.h"
#include "StaticMeshCompiler.h"
#include "SkinnedAssetCompiler.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "RenderingThread.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITOR

#include "ActorFactories/ActorFactory.h"
#include "Builders/CubeBuilder.h"
#include "Editor.h"

/**
 * Partitioned execution of the base component family in an isolated editor world with a real PCG subsystem: a Lite original whose graph
 * uses hierarchical generation dispatches to Lite local components hosted by partition actors, the legacy originals keep their legacy
 * locals, and both families coexist on the same partition actor.
 */
namespace PCGPartitionedComponentBaseTest
{
	using namespace PCGComponentTestCommon;

	// One cell of the default partition grid; the hierarchical default grid (Grid256) has the same size, so both families share cells.
	constexpr uint32 GridSize = APCGWorldActor::DefaultPartitionGridSize;
	const FVector Extent = FVector(500.0);
	const FVector CellCenter = FVector(GridSize * 0.5, GridSize * 0.5, 0.0);
	const FVector CellBorder = FVector(GridSize, GridSize * 0.5, 0.0);
	const FName UpstreamTag("PartitionTestUpstream");

	UPCGGraph* MakeComponentOutputGraph(bool bOverlap, EPCGHiGenGrid AllowedGrid)
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>();
		UPCGDataFromActorSettings* Settings = nullptr;
		UPCGNode* Node = Graph->AddNodeOfType<UPCGDataFromActorSettings>(Settings);
		Settings->Mode = EPCGGetDataFromActorMode::GetDataFromPCGComponent;
		Settings->ActorSelector.ActorFilter = EPCGActorFilter::AllWorldActors;
		Settings->ActorSelector.ActorSelection = EPCGActorSelection::ByTag;
		Settings->ActorSelector.ActorSelectionTag = UpstreamTag;
		Settings->ActorSelector.bSelectMultiple = true;
		Settings->bComponentsMustOverlapSelf = bOverlap;
		Settings->bGetDataOnAllGrids = false;
		Settings->AllowedGrids = static_cast<int32>(AllowedGrid);
		Graph->AddEdge(Node, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
		return Graph;
	}

	class FControlledInputElement : public FPCGInputForwardingElement
	{
	public:
		FControlledInputElement()
			: FPCGInputForwardingElement(FPCGDataCollection())
		{
		}

		virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override
		{
			return true;
		}

		bool bHoldExecution = true;
		mutable TSet<IPCGGraphExecutionSource*> ExecutedSources;

	protected:
		virtual bool ExecuteInternal(FPCGContext* Context) const override
		{
			ExecutedSources.Add(Context->ExecutionSource.Get());
			Context->bIsPaused = bHoldExecution;
			return !bHoldExecution && FPCGInputForwardingElement::ExecuteInternal(Context);
		}
	};

	bool ConfigureActorBasedRuntimeGeneration(UPCGComponent* InComponent)
	{
		FBoolProperty* OverrideProperty = FindFProperty<FBoolProperty>(UPCGComponent::StaticClass(), "bOverrideUseActorComponentlessGeneration");
		FBoolProperty* ComponentlessProperty = FindFProperty<FBoolProperty>(UPCGComponent::StaticClass(), "bUseActorComponentlessGeneration");
		if (!OverrideProperty || !ComponentlessProperty)
		{
			return false;
		}

		OverrideProperty->SetPropertyValue_InContainer(InComponent, true);
		ComponentlessProperty->SetPropertyValue_InContainer(InComponent, false);
		InComponent->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateAtRuntime;
		InComponent->bActivated = false;
		return true;
	}

	/** Hierarchical generation has no public setters: flips the reflected properties, as the details panel does, and notifies the graph when asked. */
	bool SetHierarchicalGeneration(UPCGGraph* InGraph, bool bEnabled, EPCGHiGenGrid InDefaultGrid, bool bNotify)
	{
		FBoolProperty* EnabledProperty = CastField<FBoolProperty>(UPCGGraph::StaticClass()->FindPropertyByName(TEXT("bUseHierarchicalGeneration")));
		FEnumProperty* DefaultGridProperty = CastField<FEnumProperty>(UPCGGraph::StaticClass()->FindPropertyByName(TEXT("HiGenGridSize")));
		if (!EnabledProperty || !DefaultGridProperty)
		{
			return false;
		}

		EnabledProperty->SetPropertyValue_InContainer(InGraph, bEnabled);
		DefaultGridProperty->GetUnderlyingProperty()->SetIntPropertyValue(DefaultGridProperty->ContainerPtrToValuePtr<void>(InGraph), static_cast<uint64>(InDefaultGrid));

		if (bNotify)
		{
			// The graph reads the edited property from the chain, as the details panel provides it.
			FEditPropertyChain PropertyChain;
			PropertyChain.AddHead(EnabledProperty);
			PropertyChain.SetActivePropertyNode(EnabledProperty);
			FPropertyChangedEvent ChangedEvent(EnabledProperty);
			FPropertyChangedChainEvent ChainEvent(PropertyChain, ChangedEvent);
			InGraph->PostEditChangeChainProperty(ChainEvent);
		}

		return true;
	}

	/** Actors placed on the grid, and the lookups the tests make on the subsystem. */
	struct FHarness : public FWorldHarness
	{
		bool TickUntil(TFunctionRef<bool()> InCondition)
		{
			for (int32 Tick = 0; Tick < MaxTicks && !InCondition(); ++Tick)
			{
				Subsystem->Tick(TickDeltaSeconds);
				FTSTicker::GetCoreTicker().Tick(TickDeltaSeconds);
			}
			return InCondition();
		}

		AActor* SpawnActorAt(const FVector& InLocation)
		{
			AActor* Actor = SpawnActor({}, Extent);
			Actor->SetActorLocation(InLocation);
			return Actor;
		}

		/** Points on the hierarchical default grid: a partitioned component runs them on its local components. */
		UPCGGraph* MakeHierarchicalGraph(int32 InNumPoints)
		{
			UPCGGraph* Graph = MakePointsGraph(InNumPoints);
			return SetHierarchicalGeneration(Graph, /*bEnabled=*/true, EPCGHiGenGrid::Grid256, /*bNotify=*/false) ? Graph : nullptr;
		}

		/** Points created on the unbounded grid, handed through a grid size node to an output on Grid256: the original produces, the local components consume. */
		UPCGGraph* MakeCrossGridGraph(int32 InNumPoints)
		{
			TArray<FTransform> Transforms;
			for (int32 Index = 0; Index < InNumPoints; ++Index)
			{
				Transforms.Emplace(FVector(100.0 * Index, 0.0, 0.0));
			}

			UPCGGraph* Graph = NewObject<UPCGGraph>();
			UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, Transforms);

			UPCGHiGenGridSizeSettings* GridSizeSettings = nullptr;
			UPCGNode* GridSizeNode = Graph->AddNodeOfType<UPCGHiGenGridSizeSettings>(GridSizeSettings);

			Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, GridSizeNode, PCGPinConstants::DefaultInputLabel);
			Graph->AddEdge(GridSizeNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);

			return SetHierarchicalGeneration(Graph, /*bEnabled=*/true, EPCGHiGenGrid::Unbounded, /*bNotify=*/false) ? Graph : nullptr;
		}

		TArray<UPCGComponentBase*> GetLocalComponents(UPCGComponentBase* InOriginal) const
		{
			TArray<UPCGComponentBase*> LocalComponents;
			Subsystem->ForAllRegisteredLocalComponentBases(InOriginal, [&LocalComponents](UPCGComponentBase* InLocalComponent) { LocalComponents.Add(InLocalComponent); });
			return LocalComponents;
		}

		int32 CountMappedPartitionActors(const UPCGComponentBase* InOriginal) const
		{
			return Subsystem->GetPCGComponentPartitionActorMappings(InOriginal).Num();
		}

		/** The partition actor the original maps to, null unless there is exactly one. */
		APCGPartitionActor* GetSinglePartitionActor(const UPCGComponentBase* InOriginal) const
		{
			const TSet<TObjectPtr<APCGPartitionActor>> PartitionActors = Subsystem->GetPCGComponentPartitionActorMappings(InOriginal);
			return PartitionActors.Num() == 1 ? PartitionActors.CreateConstIterator()->Get() : nullptr;
		}

		int32 CountPartitionActors() const
		{
			int32 Count = 0;
			for (TActorIterator<APCGPartitionActor> It(World); It; ++It)
			{
				++Count;
			}

			return Count;
		}
	};
}

using FPCGPartitionedComponentBaseTest = PCGComponentTestCommon::FComponentAutomationTest;

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionLitePartitionedTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.LitePartitionedByHierarchicalGeneration", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionLitePartitionedTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	AActor* Actor = Harness.SpawnActorAt(CellCenter);
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Actor);
	UPCGGraph* Graph = Harness.MakeHierarchicalGraph(3);
	UTEST_NOT_NULL("Hierarchical graph", Graph);

	UTEST_FALSE("Not partitioned without a graph", Lite->IsPartitioned());
	Harness.AssignGraph(Lite, Graph);
	UTEST_TRUE("Partitioned by the graph", Lite->IsPartitioned());
	UTEST_TRUE("Partitioned for the execution", Lite->GetExecutionState().IsPartitioned());
	UTEST_EQUAL("Partition actor created on registration", Harness.CountPartitionActors(), 1);
	UTEST_EQUAL("No local before generation", Harness.CountMappedPartitionActors(Lite), 0);

	UTEST_TRUE("Generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	TestGenerationStatuses(TEXT("Local then original completed"), Harness.GenerationStatuses, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });

	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Lite);
	UTEST_NOT_NULL("One partition actor mapped", PartitionActor);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Lite);
	UTEST_NOT_NULL("Local component", Local);
	UTEST_TRUE("Local is a Lite component", Local->GetClass() == UPCGComponentLite::StaticClass());
	UTEST_TRUE("Local is flagged local", Local->IsLocalComponent());
	UTEST_FALSE("Local is not partitioned itself", Local->IsPartitioned());
	UTEST_EQUAL("Local grid size", Local->GetGenerationGridSize(), GridSize);
	UTEST_EQUAL("Local grid size for the execution", Local->GetExecutionState().GetGenerationGridSize(), GridSize);
	UTEST_TRUE("Local resolves its original", PartitionActor->GetOriginalComponentBase(Local) == Lite);
	UTEST_TRUE("Local original source", Local->GetExecutionState().GetOriginalSource() == Lite);
	UTEST_TRUE("Local found by grid cell", Lite->GetExecutionState().GetLocalSource(Lite->GetGridDescriptor(GridSize), PartitionActor->GetGridCoord()) == Local);
	UTEST_TRUE("Local generated", Local->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Local output", CountOutputPoints(Local), 3);
	UTEST_TRUE("Original generated", Lite->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Original retains no output of its own", CountOutputPoints(Lite), 0);
	UTEST_EQUAL("One local hosted", PartitionActor->GetAllLocalComponentBases().Num(), 1);
	UTEST_TRUE("Partition actor holds a graph instance", PartitionActor->HasGraphInstances());

	UTEST_TRUE("Cleanup accepted", Cleanup(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Cleanup completed", Harness.TickUntilIdle());
	UTEST_FALSE("Original cleaned", Lite->GetExecutionState().IsGenerated());
	UTEST_TRUE("Local removed", PartitionActor->GetLocalComponentBase(Lite) == nullptr);
	UTEST_FALSE("Partition actor emptied", PartitionActor->HasGraphInstances());
	UTEST_EQUAL("Mapping removed", Harness.CountMappedPartitionActors(Lite), 0);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionLegacyLocalsTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.LegacyOriginalsCreateLegacyLocals", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionLegacyLocalsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGGraph* Graph = MakePointsGraph(2);

	UPCGComponent* Legacy = Harness.AddComponent<UPCGComponent>(Harness.SpawnActorAt(CellCenter));
	UPCGPartitionedComponentTestDerivedLegacy* Derived = Harness.AddComponent<UPCGPartitionedComponentTestDerivedLegacy>(Harness.SpawnActorAt(CellCenter));
	Legacy->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;
	Derived->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;
	Harness.AssignGraph(Legacy, Graph);
	Harness.AssignGraph(Derived, Graph);

	Legacy->SetIsPartitioned(true);
	Derived->SetIsPartitioned(true);
	UTEST_TRUE("Legacy partitioned", Legacy->IsPartitioned());
	UTEST_TRUE("Derived partitioned", Derived->IsPartitioned());

	UTEST_TRUE("Legacy generation accepted", Generate(Legacy) != InvalidPCGTaskId);
	UTEST_TRUE("Derived generation accepted", Generate(Derived) != InvalidPCGTaskId);
	UTEST_TRUE("Generations completed", Harness.TickUntilIdle());

	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Legacy);
	UTEST_NOT_NULL("One partition actor", PartitionActor);
	UTEST_TRUE("Both originals share the cell", Harness.GetSinglePartitionActor(Derived) == PartitionActor);

	UPCGComponentBase* LegacyLocal = PartitionActor->GetLocalComponentBase(Legacy);
	UTEST_NOT_NULL("Legacy local", LegacyLocal);
	UTEST_TRUE("Legacy local is a native legacy component", LegacyLocal->GetClass() == UPCGComponent::StaticClass());
	UTEST_TRUE("Legacy local resolves its original", PartitionActor->GetOriginalComponentBase(LegacyLocal) == Legacy);
	UTEST_TRUE("Legacy original lookup", LegacyLocal->GetOriginalComponentBase() == Legacy);
	UTEST_TRUE("Legacy local generated", LegacyLocal->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Legacy local output", CountOutputPoints(LegacyLocal), 2);

	UPCGComponentBase* DerivedLocal = PartitionActor->GetLocalComponentBase(Derived);
	UTEST_NOT_NULL("Derived original has a local", DerivedLocal);
	UTEST_TRUE("Derived local preserves the original class", DerivedLocal->GetClass() == Derived->GetClass());
	UTEST_TRUE("Derived local resolves its original", PartitionActor->GetOriginalComponentBase(DerivedLocal) == Derived);

	UTEST_EQUAL("Both locals hosted", PartitionActor->GetAllLocalComponentBases().Num(), 2);
	UTEST_EQUAL("Both originals mapped", PartitionActor->GetAllOriginalComponentBases().Num(), 2);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionMixedOriginalsTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.MixedOriginalsShareAPartitionActor", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionMixedOriginalsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;

	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
	UPCGGraph* LiteGraph = Harness.MakeHierarchicalGraph(3);
	UTEST_NOT_NULL("Hierarchical graph", LiteGraph);
	Harness.AssignGraph(Lite, LiteGraph);

	UPCGComponent* Legacy = Harness.AddComponent<UPCGComponent>(Harness.SpawnActorAt(CellCenter));
	Legacy->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;
	Harness.AssignGraph(Legacy, MakePointsGraph(2));
	Legacy->SetIsPartitioned(true);

	UTEST_TRUE("Lite generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Legacy generation accepted", Generate(Legacy) != InvalidPCGTaskId);
	UTEST_TRUE("Generations completed", Harness.TickUntilIdle());

	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Lite);
	UTEST_NOT_NULL("One partition actor", PartitionActor);
	UTEST_TRUE("Both families share the partition actor", Harness.GetSinglePartitionActor(Legacy) == PartitionActor);
	UTEST_EQUAL("One partition actor in the world", Harness.CountPartitionActors(), 1);

	UPCGComponentBase* LiteLocal = PartitionActor->GetLocalComponentBase(Lite);
	UPCGComponentBase* LegacyLocal = PartitionActor->GetLocalComponentBase(Legacy);
	UTEST_NOT_NULL("Lite local", LiteLocal);
	UTEST_NOT_NULL("Legacy local", LegacyLocal);
	UTEST_TRUE("Lite local is Lite", LiteLocal->IsA<UPCGComponentLite>());
	UTEST_TRUE("Legacy local is legacy", LegacyLocal->GetClass() == UPCGComponent::StaticClass());
	UTEST_TRUE("Locals are distinct", LiteLocal != LegacyLocal);
	UTEST_TRUE("Each local resolves its own original", PartitionActor->GetOriginalComponentBase(LiteLocal) == Lite && PartitionActor->GetOriginalComponentBase(LegacyLocal) == Legacy);
	UTEST_EQUAL("Lite local output", CountOutputPoints(LiteLocal), 3);
	UTEST_EQUAL("Legacy local output", CountOutputPoints(LegacyLocal), 2);
	UTEST_EQUAL("Both locals hosted", PartitionActor->GetAllLocalComponentBases().Num(), 2);

	TArray<UPCGComponent*> LegacyLocals;
	const auto AddLegacyLocal = [&LegacyLocals](UPCGComponent* InLocalComponent) { LegacyLocals.Add(InLocalComponent); };
	const FBoxCenterAndExtent OverlappingBounds(Legacy->GetExecutionState().GetBounds());
	const FBoxCenterAndExtent OutsideBounds(FBox(FVector(-200000.0), FVector(-100000.0)));
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UTEST_EQUAL("Legacy original list excludes Lite", PartitionActor->GetAllOriginalPCGComponents().Num(), 1);
	UTEST_TRUE("Legacy original list retains legacy", PartitionActor->GetAllOriginalPCGComponents().Contains(Legacy));
	UTEST_TRUE("Legacy subsystem lookup resolves legacy local", Harness.Subsystem->GetLocalComponent(Legacy->GetGridDescriptor(GridSize), PartitionActor->GetGridCoord(), Legacy) == LegacyLocal);
	Harness.Subsystem->ForAllRegisteredLocalComponents(Legacy, AddLegacyLocal);
	UTEST_EQUAL("Legacy API visits one local", LegacyLocals.Num(), 1);
	UTEST_TRUE("Legacy API visits the legacy local", LegacyLocals[0] == LegacyLocal);
	LegacyLocals.Reset();
	Harness.Subsystem->ForAllRegisteredIntersectingLocalComponents(Legacy, OverlappingBounds, AddLegacyLocal);
	UTEST_EQUAL("Legacy bounds API visits one local", LegacyLocals.Num(), 1);
	UTEST_TRUE("Legacy bounds API visits the legacy local", LegacyLocals[0] == LegacyLocal);
	LegacyLocals.Reset();
	Harness.Subsystem->ForAllRegisteredIntersectingLocalComponents(Legacy, OutsideBounds, AddLegacyLocal);
	UTEST_TRUE("Legacy bounds API excludes non-overlapping locals", LegacyLocals.IsEmpty());
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	TArray<UPCGComponentBase*> LiteLocals;
	const auto AddLiteLocal = [&LiteLocals](UPCGComponentBase* InLocalComponent) { LiteLocals.Add(InLocalComponent); };
	Harness.Subsystem->ForAllRegisteredIntersectingLocalComponentBases(Lite, OverlappingBounds, AddLiteLocal);
	UTEST_EQUAL("Base bounds API visits one Lite local", LiteLocals.Num(), 1);
	UTEST_TRUE("Base bounds API visits the Lite local", LiteLocals[0] == LiteLocal);
	LiteLocals.Reset();
	Harness.Subsystem->ForAllRegisteredIntersectingLocalComponentBases(Lite, OutsideBounds, AddLiteLocal);
	UTEST_TRUE("Base bounds API excludes non-overlapping locals", LiteLocals.IsEmpty());

	// Cleaning one original leaves the other's local untouched.
	UTEST_TRUE("Lite cleanup accepted", Cleanup(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Lite cleanup completed", Harness.TickUntilIdle());
	UTEST_TRUE("Lite local removed", PartitionActor->GetLocalComponentBase(Lite) == nullptr);
	UTEST_TRUE("Legacy local kept", PartitionActor->GetLocalComponentBase(Legacy) == LegacyLocal);
	UTEST_TRUE("Legacy local still generated", LegacyLocal->GetExecutionState().IsGenerated());
	UTEST_TRUE("Partition actor still hosts a graph instance", PartitionActor->HasGraphInstances());

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionHierarchicalToggleTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.HierarchicalGenerationToggleRebuildsLocals", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionHierarchicalToggleTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
	UPCGGraph* Graph = Harness.MakeHierarchicalGraph(3);
	UTEST_NOT_NULL("Hierarchical graph", Graph);
	Harness.AssignGraph(Lite, Graph);

	UTEST_TRUE("Generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Lite);
	UTEST_NOT_NULL("Partitioned generation", PartitionActor);
	UTEST_NOT_NULL("Local generated", PartitionActor->GetLocalComponentBase(Lite));

	// The graph drops hierarchical generation: the component is no longer partitioned, its local goes away and it generates on itself.
	UTEST_TRUE("Hierarchical generation disabled", SetHierarchicalGeneration(Graph, /*bEnabled=*/false, EPCGHiGenGrid::Grid256, /*bNotify=*/true));
	UTEST_TRUE("Refresh completed", Harness.TickUntilIdle());
	UTEST_FALSE("No longer partitioned", Lite->IsPartitioned());
	UTEST_TRUE("Local removed", PartitionActor->GetLocalComponentBase(Lite) == nullptr);
	UTEST_EQUAL("Mapping removed", Harness.CountMappedPartitionActors(Lite), 0);
	UTEST_TRUE("Regenerated on the original", Lite->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Original output", CountOutputPoints(Lite), 3);

	// And back: the original's own content gives way to the local's.
	UTEST_TRUE("Hierarchical generation enabled", SetHierarchicalGeneration(Graph, /*bEnabled=*/true, EPCGHiGenGrid::Grid256, /*bNotify=*/true));
	UTEST_TRUE("Refresh completed", Harness.TickUntilIdle());
	UTEST_TRUE("Partitioned again", Lite->IsPartitioned());
	UTEST_TRUE("Same partition actor reused", Harness.GetSinglePartitionActor(Lite) == PartitionActor);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Lite);
	UTEST_NOT_NULL("Local recreated", Local);
	UTEST_TRUE("Local generated", Local->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Local output", CountOutputPoints(Local), 3);
	UTEST_EQUAL("Original output released", CountOutputPoints(Lite), 0);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionBoundsChangeTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.BoundsChangeRemovesStaleLocals", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionBoundsChangeTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	AActor* Actor = Harness.SpawnActorAt(CellBorder);
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Actor);
	UPCGGraph* Graph = Harness.MakeHierarchicalGraph(1);
	UTEST_NOT_NULL("Hierarchical graph", Graph);
	Harness.AssignGraph(Lite, Graph);

	UTEST_TRUE("Generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	UTEST_EQUAL("Two cells covered", Harness.CountMappedPartitionActors(Lite), 2);
	UTEST_EQUAL("Two locals", Harness.GetLocalComponents(Lite).Num(), 2);

	// The actor moves inside one cell; the refresh remaps the component and the other cell releases its local.
	Actor->SetActorLocation(CellCenter);
	Lite->Refresh();
	UTEST_TRUE("Refresh completed", Harness.TickUntilIdle());
	UTEST_EQUAL("One cell covered", Harness.CountMappedPartitionActors(Lite), 1);
	UTEST_EQUAL("One local", Harness.GetLocalComponents(Lite).Num(), 1);

	int32 NumPartitionActorsHostingTheComponent = 0;
	for (TActorIterator<APCGPartitionActor> It(Harness.World); It; ++It)
	{
		NumPartitionActorsHostingTheComponent += It->GetLocalComponentBase(Lite) ? 1 : 0;
	}
	UTEST_EQUAL("Stale local removed from the left cell", NumPartitionActorsHostingTheComponent, 1);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionCrossGridTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.CrossGridDataReachesLocals", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionCrossGridTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
	UPCGGraph* Graph = Harness.MakeCrossGridGraph(3);
	UTEST_NOT_NULL("Cross-grid graph", Graph);
	Harness.AssignGraph(Lite, Graph);
	UTEST_TRUE("Partitioned", Lite->IsPartitioned());

	UTEST_TRUE("Generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	TestGenerationStatuses(TEXT("Local and original completed"), Harness.GenerationStatuses, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });

	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Lite);
	UTEST_NOT_NULL("One partition actor", PartitionActor);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Lite);
	UTEST_NOT_NULL("Local component", Local);

	// The points are created on the unbounded grid by the original and reach the output on the local through the grid linkage.
	UTEST_TRUE("Original generated", Lite->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Original retains no output", CountOutputPoints(Lite), 0);
	UTEST_TRUE("Local generated", Local->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Local received the points", CountOutputPoints(Local), 3);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionReconstructionTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.ReconstructionRemapsLocals", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionReconstructionTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	AActor* Actor = Harness.SpawnActorAt(CellCenter);
	UPCGComponentLite* Replaced = Harness.AddComponent<UPCGComponentLite>(Actor, TEXT("PCGLite"), /*bCreatedByConstructionScript=*/true);
	UPCGGraph* Graph = Harness.MakeHierarchicalGraph(3);
	UTEST_NOT_NULL("Hierarchical graph", Graph);
	Harness.AssignGraph(Replaced, Graph);

	UTEST_TRUE("Generation accepted", Generate(Replaced) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Replaced);
	UTEST_NOT_NULL("One partition actor", PartitionActor);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Replaced);
	UTEST_NOT_NULL("Local component", Local);

	// Mirrors AActor::RerunConstructionScripts: snapshot, destroy, recreate under the same name, apply.
	UPCGComponentLite* Replacement = nullptr;
	{
		TGuardValue<bool> ReconstructionGuard(GIsReconstructingBlueprintInstances, true);
		FComponentInstanceDataCache InstanceDataCache(Actor);

		Actor->DestroyConstructedComponents();
		Replacement = Harness.AddComponent<UPCGComponentLite>(Actor, TEXT("PCGLite"), /*bCreatedByConstructionScript=*/true);
		Replacement->SetGraphInterface(Graph);

		InstanceDataCache.ApplyToActor(Actor, ECacheApplyPhase::PostUserConstructionScript);
	}

	UTEST_TRUE("Idle", Harness.TickUntilIdle());
	UTEST_TRUE("Local survived", IsValid(Local));
	UTEST_TRUE("Replacement is generated", Replacement->GetExecutionState().IsGenerated());
	UTEST_TRUE("Local remapped to the replacement", PartitionActor->GetLocalComponentBase(Replacement) == Local);
	UTEST_TRUE("Local resolves the replacement", PartitionActor->GetOriginalComponentBase(Local) == Replacement);
	UTEST_TRUE("Replaced instance forgotten", PartitionActor->GetLocalComponentBase(Replaced) == nullptr);
	UTEST_EQUAL("Replacement mapped", Harness.CountMappedPartitionActors(Replacement), 1);
	UTEST_EQUAL("Replaced instance unmapped", Harness.CountMappedPartitionActors(Replaced), 0);
	UTEST_TRUE("Local keeps its content", Local->GetExecutionState().IsGenerated());
	TestGenerationStatuses(TEXT("Nothing regenerated"), Harness.GenerationStatuses, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionReregistrationTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.PartitionActorReregistrationRebuildsLookups", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionReregistrationTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
	UPCGGraph* Graph = Harness.MakeHierarchicalGraph(3);
	UTEST_NOT_NULL("Hierarchical graph", Graph);
	Harness.AssignGraph(Lite, Graph);

	UTEST_TRUE("Generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Lite);
	UTEST_NOT_NULL("One partition actor", PartitionActor);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Lite);
	UTEST_NOT_NULL("Local component", Local);

	// As a streaming round trip would: the partition actor leaves the subsystem and comes back, rebuilding its lookups from its records.
	PartitionActor->UnregisterAllComponents();
	UTEST_EQUAL("Unmapped while unregistered", Harness.CountMappedPartitionActors(Lite), 0);

	PartitionActor->RegisterAllComponents();
	UTEST_TRUE("Idle", Harness.TickUntilIdle());
	UTEST_EQUAL("Mapped again", Harness.CountMappedPartitionActors(Lite), 1);
	UTEST_TRUE("Same local found", PartitionActor->GetLocalComponentBase(Lite) == Local);
	UTEST_TRUE("Local resolves its original", PartitionActor->GetOriginalComponentBase(Local) == Lite);
	UTEST_TRUE("Local keeps its content", Local->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Local output", CountOutputPoints(Local), 3);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionSynchronizationOrderTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Order.SynchronizeBeforeGraphNotification", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionSynchronizationOrderTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGPartitionedComponentOrderTestProbe* Original = Harness.AddComponent<UPCGPartitionedComponentOrderTestProbe>(Harness.SpawnActorAt(CellCenter));
	UTEST_TRUE("Actor-based runtime generation configured", ConfigureActorBasedRuntimeGeneration(Original));
	Original->InputType = EPCGComponentInput::Landscape;
	Original->bOverrideGenerationRadii = true;
	FStructProperty* RadiusProperty = FindFProperty<FStructProperty>(FPCGRuntimeGenerationRadii::StaticStruct(), "Radius25600");
	UTEST_NOT_NULL("Generation radius property", RadiusProperty);
	RadiusProperty->ContainerPtrToValuePtr<FPerQualityLevelFloat>(&Original->GenerationRadii)->Default = 12345.0f;
	Original->GenerationRadii.ComputeHash();
	TSubclassOf<UPCGSchedulingPolicyBase> ExpectedPolicyClassDuringNotification = Original->SchedulingPolicyClass;
	Original->SchedulingPolicyClass = nullptr;
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(2));
	Original->SetIsPartitioned(true);

	int32 NumLocalGraphChanges = 0;
	Original->Observer = [this, Original, &NumLocalGraphChanges, &ExpectedPolicyClassDuringNotification](EPCGComponentOrderTestEvent Event, UPCGPartitionedComponentOrderTestProbe* Component)
	{
		if (Event == EPCGComponentOrderTestEvent::GraphChanged && Component->IsLocalComponent())
		{
			++NumLocalGraphChanges;
			TestTrue("Trigger copied before graph notification", Component->GenerationTrigger == Original->GenerationTrigger);
			TestTrue("Input copied before graph notification", Component->InputType == Original->InputType);
			TestEqual("Activation copied before graph notification", Component->bActivated, Original->bActivated);
			TestEqual("Radius override copied before graph notification", Component->bOverrideGenerationRadii, Original->bOverrideGenerationRadii);
			TestTrue("Radii copied before graph notification", Component->GenerationRadii == Original->GenerationRadii);
			TestTrue("Original relationship available during notification", Component->GetOriginalComponentBase() == Original);
			TestTrue("Scheduling policy finalized after graph notification", Component->SchedulingPolicyClass == ExpectedPolicyClassDuringNotification);
		}
	};
	ON_SCOPE_EXIT { Original->Observer = nullptr; };

	UTEST_NOT_NULL("PCG world actor", Harness.Subsystem->GetPCGWorldActor());
	APCGPartitionActor* PartitionActor = Harness.Subsystem->FindOrCreatePCGPartitionActor(Original->GetGridDescriptor(GridSize), FIntVector::ZeroValue, true);
	UTEST_NOT_NULL("Runtime partition actor", PartitionActor);
	PartitionActor->AddGraphInstance(Original);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Original);
	UTEST_NOT_NULL("Runtime local", Local);
	UTEST_EQUAL("New local notified", NumLocalGraphChanges, 1);
	UTEST_FALSE("Runtime local has no editor refresh", Local->IsRefreshInProgress());

	Original->SchedulingPolicyClass = ExpectedPolicyClassDuringNotification;
	ExpectedPolicyClassDuringNotification = nullptr;
	{
		// Isolate synchronization of an existing local from the scheduler's destruction of locals on original graph changes.
		TGuardValue<FOnPCGGraphChanged> NotificationGuard(Original->GetGraphInstance()->OnGraphChangedDelegate, FOnPCGGraphChanged());
		Original->GetGraphInstance()->SetGraph(Harness.MakeHierarchicalGraph(4));
	}
	PartitionActor->AddGraphInstance(Original);
	UTEST_TRUE("Existing local reused", PartitionActor->GetLocalComponentBase(Original) == Local);
	UTEST_EQUAL("Existing local notified of replacement", NumLocalGraphChanges, 2);
	UTEST_TRUE("Scheduling policy finalized after synchronization", CastChecked<UPCGComponent>(Local)->SchedulingPolicyClass == Original->SchedulingPolicyClass);
	UTEST_FALSE("Graph replacement has no editor refresh", Local->IsRefreshInProgress());
	UTEST_TRUE("Replacement notifications drained", Harness.TickUntilIdle());

	APCGPartitionActor* RuntimeCallbackActor = Harness.Subsystem->FindOrCreatePCGPartitionActor(Original->GetGridDescriptor(GridSize), FIntVector(1, 0, 0), true);
	UTEST_NOT_NULL("Partition actor for runtime callback", RuntimeCallbackActor);
	ExpectedPolicyClassDuringNotification = Original->SchedulingPolicyClass;
	{
		// Select OnGraphChangedAtRuntime without involving the editor's active play world.
		TGuardValue<bool> PlayWorldGuard(GIsPlayInEditorWorld, true);
		RuntimeCallbackActor->AddGraphInstance(Original);
	}
	UTEST_EQUAL("Runtime graph callback observed", NumLocalGraphChanges, 3);
	UPCGComponentBase* RuntimeCallbackLocal = RuntimeCallbackActor->GetLocalComponentBase(Original);
	UTEST_NOT_NULL("Local initialized through runtime callback", RuntimeCallbackLocal);
	UTEST_FALSE("Runtime callback has no editor refresh", RuntimeCallbackLocal->IsRefreshInProgress());
	UTEST_TRUE("Runtime notifications drained", Harness.TickUntilIdle());
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionRuntimeRefreshOrderTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Order.NativeRuntimeLocalDoesNotQueueEditorRefresh", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionRuntimeRefreshOrderTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	UTEST_FALSE("Editor refresh must not be suppressed by commandlet mode", IsRunningCommandlet());
	FHarness Harness;
	UPCGComponent* Original = Harness.AddComponent<UPCGComponent>(Harness.SpawnActorAt(CellCenter));
	UTEST_TRUE("Actor-based runtime generation configured", ConfigureActorBasedRuntimeGeneration(Original));
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(2));
	Original->SetIsPartitioned(true);
	UTEST_NOT_NULL("PCG world actor", Harness.Subsystem->GetPCGWorldActor());
	APCGPartitionActor* PartitionActor = Harness.Subsystem->FindOrCreatePCGPartitionActor(Original->GetGridDescriptor(GridSize), FIntVector::ZeroValue, true);
	UTEST_NOT_NULL("Runtime partition actor", PartitionActor);
	PartitionActor->AddGraphInstance(Original);
	UPCGComponent* Local = Cast<UPCGComponent>(PartitionActor->GetLocalComponentBase(Original));
	UTEST_NOT_NULL("Native legacy local", Local);
	UTEST_TRUE("Native local class", Local->GetClass() == UPCGComponent::StaticClass());
	UTEST_TRUE("Runtime policy inherited", Local->IsManagedByRuntimeGenSystem());
	UTEST_FALSE("No queued editor OnRefresh", Local->IsRefreshInProgress());
	UTEST_TRUE("Deferred work completes without runtime OnRefresh assertion", Harness.TickUntilIdle());
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionDirtyOrderTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Order.OriginalCachesInvalidatedBeforeLocals", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionDirtyOrderTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGPartitionedComponentOrderTestProbe* Original = Harness.AddComponent<UPCGPartitionedComponentOrderTestProbe>(Harness.SpawnActorAt(CellCenter));
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(2));
	Original->SetIsPartitioned(true);
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	Original->InputType = EPCGComponentInput::Landscape;

	const FName CacheNames[] = { "CachedActorData", "CachedLandscapeData", "CachedLandscapeHeightData", "CachedInputData", "CachedPCGData" };
	TArray<FObjectPropertyBase*> CacheProperties;
	for (FName CacheName : CacheNames)
	{
		FObjectPropertyBase* Property = FindFProperty<FObjectPropertyBase>(UPCGComponent::StaticClass(), CacheName);
		UTEST_NOT_NULL("Legacy cache property", Property);
		CacheProperties.Add(Property);
	}
	UPCGParamData* CachedData = NewObject<UPCGParamData>();
	const EPCGComponentDirtyFlag DirtyFlags[] = { EPCGComponentDirtyFlag::Actor, EPCGComponentDirtyFlag::Landscape, EPCGComponentDirtyFlag::Input };
	ON_SCOPE_EXIT { Original->Observer = nullptr; };
	for (int32 CaseIndex = 0; CaseIndex < UE_ARRAY_COUNT(DirtyFlags); ++CaseIndex)
	{
		for (FObjectPropertyBase* Property : CacheProperties)
		{
			Property->SetObjectPropertyValue_InContainer(Original, CachedData);
		}

		int32 NumLocalNotifications = 0;
		Original->bDirtyGenerated = false;
		const int32 FirstInvalidatedCache = CaseIndex == 0 ? 0 : (CaseIndex == 1 ? 1 : 3);
		Original->Observer = [this, Original, &CacheProperties, FirstInvalidatedCache, &NumLocalNotifications](EPCGComponentOrderTestEvent Event, UPCGPartitionedComponentOrderTestProbe* Component) //-V1047
		{
			if (Event == EPCGComponentOrderTestEvent::DirtyGenerated && Component->IsLocalComponent())
			{
				++NumLocalNotifications;
				TestTrue("Original already dirty at local callback", Original->bDirtyGenerated);
				for (int32 CacheIndex = FirstInvalidatedCache; CacheIndex < CacheProperties.Num(); ++CacheIndex)
				{
					TestNull(*CacheProperties[CacheIndex]->GetName(), CacheProperties[CacheIndex]->GetObjectPropertyValue_InContainer(Original));
				}
			}
		};
		Original->DirtyGenerated(DirtyFlags[CaseIndex]);
		UTEST_EQUAL("One local dirtied", NumLocalNotifications, 1);
		Original->DirtyGenerated(DirtyFlags[CaseIndex], /*bDispatchToLocalSources=*/false);
		UTEST_EQUAL("Dispatch-disabled call stays on original", NumLocalNotifications, 1);
		Original->Observer = nullptr;
	}
	Original->DirtyGenerated(EPCGComponentDirtyFlag::Actor, /*bDispatchToLocalSources=*/false);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionDestructionOrderTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Order.DestructionHookRetainsOriginalUntilSuper", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionDestructionOrderTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGPartitionedComponentOrderTestProbe* Original = Harness.AddComponent<UPCGPartitionedComponentOrderTestProbe>(Harness.SpawnActorAt(CellCenter));
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(2));
	Original->SetIsPartitioned(true);
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Original);
	UTEST_NOT_NULL("Partition actor", PartitionActor);
	UPCGPartitionedComponentOrderTestProbe* Local = Cast<UPCGPartitionedComponentOrderTestProbe>(PartitionActor->GetLocalComponentBase(Original));
	UTEST_NOT_NULL("Observed local", Local);
	TArray<EPCGComponentOrderTestEvent> Events;
	Local->Observer = [this, Original, &Events](EPCGComponentOrderTestEvent Event, UPCGPartitionedComponentOrderTestProbe* Component)
	{
		if (Event == EPCGComponentOrderTestEvent::DestroyBeforeSuper)
		{
			Events.Add(Event);
			TestTrue("Original available before Super", Component->GetOriginalComponentBase() == Original);
		}
		else if (Event == EPCGComponentOrderTestEvent::DestroyAfterSuper)
		{
			Events.Add(Event);
			TestNull("Original removed by Super", Component->GetOriginalComponentBase());
		}
	};
	Local->DestroyComponent();
	Local->Observer = nullptr;
	UTEST_EQUAL("Both hook boundaries observed", Events.Num(), 2);
	UTEST_TRUE("Pre-Super observed first", Events[0] == EPCGComponentOrderTestEvent::DestroyBeforeSuper);
	UTEST_TRUE("Post-Super observed last", Events[1] == EPCGComponentOrderTestEvent::DestroyAfterSuper);
	UTEST_NULL("Partition actor no longer maps the local", PartitionActor->GetLocalComponentBase(Original));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionTransientOrderTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Order.LocalTransientStateUpdatedAfterSuper", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionTransientOrderTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGPartitionedComponentOrderTestProbe* Original = Harness.AddComponent<UPCGPartitionedComponentOrderTestProbe>(Harness.SpawnActorAt(CellCenter));
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(2));
	Original->SetIsPartitioned(true);
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Original);
	UTEST_NOT_NULL("Partition actor", PartitionActor);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Original);
	UTEST_NOT_NULL("Local", Local);
	int32 NumOriginalCallbacks = 0;
	EPCGEditorDirtyMode ExpectedEditingMode = EPCGEditorDirtyMode::Preview;
	Original->Observer = [this, Original, Local, &NumOriginalCallbacks, &ExpectedEditingMode](EPCGComponentOrderTestEvent Event, UPCGPartitionedComponentOrderTestProbe* Component)
	{
		if (Event == EPCGComponentOrderTestEvent::TransientStateAfterSuper && Component == Original)
		{
			++NumOriginalCallbacks;
			TestTrue("Local editing mode updated after Super", Local->GetEditingMode() == ExpectedEditingMode);
			TestEqual("Local transient flag updated after Super", Local->HasAnyFlags(RF_Transient), ExpectedEditingMode == EPCGEditorDirtyMode::Preview);
		}
	};
	ON_SCOPE_EXIT { Original->Observer = nullptr; };
	Original->ChangeTransientState(EPCGEditorDirtyMode::Preview);
	UTEST_EQUAL("Original callback observed", NumOriginalCallbacks, 1);
	UTEST_TRUE("Local preview after callback returns", Local->GetEditingMode() == EPCGEditorDirtyMode::Preview);
	UTEST_TRUE("Preview local is transient", Local->HasAnyFlags(RF_Transient));
	ExpectedEditingMode = EPCGEditorDirtyMode::Normal;
	Original->ChangeTransientState(EPCGEditorDirtyMode::Normal);
	UTEST_EQUAL("Both original callbacks observed", NumOriginalCallbacks, 2);
	UTEST_TRUE("Local normal after callback returns", Local->GetEditingMode() == EPCGEditorDirtyMode::Normal);
	UTEST_FALSE("Normal local is persistent", Local->HasAnyFlags(RF_Transient));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionPreGraphOrderTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Order.BoundsPrimedBeforeGenerationStarts", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionPreGraphOrderTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGPartitionedComponentOrderTestProbe* Original = Harness.AddComponent<UPCGPartitionedComponentOrderTestProbe>(Harness.SpawnActorAt(CellCenter));
	Harness.AssignGraph(Original, Harness.MakeCrossGridGraph(2));
	Original->SetIsPartitioned(true);
	int32 NumStarts = 0;
	Original->Observer = [this, &NumStarts](EPCGComponentOrderTestEvent Event, UPCGPartitionedComponentOrderTestProbe* Component)
	{
		if (Event == EPCGComponentOrderTestEvent::StartGeneration)
		{
			++NumStarts;
			TestTrue("Bounds primed", IPCGBaseSubsystem::GetExecutionCacheEntry(Component, PCGPerExecutionCacheGuids::Bounds).IsSet());
			TestTrue("Local-space bounds primed", IPCGBaseSubsystem::GetExecutionCacheEntry(Component, PCGPerExecutionCacheGuids::LocalSpaceBounds).IsSet());
			TestTrue("Total bounds primed", IPCGBaseSubsystem::GetExecutionCacheEntry(Component, PCGPerExecutionCacheGuids::TotalBounds).IsSet());
			if (Component->IsLocalComponent())
			{
				TestTrue("Original bounds primed", IPCGBaseSubsystem::GetExecutionCacheEntry(Component, PCGPerExecutionCacheGuids::OriginalBounds).IsSet());
				TestTrue("Original local-space bounds primed", IPCGBaseSubsystem::GetExecutionCacheEntry(Component, PCGPerExecutionCacheGuids::OriginalLocalSpaceBounds).IsSet());
			}
		}
	};
	ON_SCOPE_EXIT { Original->Observer = nullptr; };
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	UTEST_EQUAL("Original and local pre-graph observed", NumStarts, 2);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionRecordSaveTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Serialization.PreviewRecords", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionRecordSaveTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentTestCommon;
	FActorHarness Originals;
	APCGPartitionActor* PartitionActor = NewObject<APCGPartitionActor>();
	FMapProperty* RecordsProperty = FindFProperty<FMapProperty>(APCGPartitionActor::StaticClass(), "LocalToOriginalBase");
	FMapProperty* PreviewProperty = FindFProperty<FMapProperty>(APCGPartitionActor::StaticClass(), "LoadedPreviewComponents");
	UTEST_NOT_NULL("Active records property", RecordsProperty);
	UTEST_NOT_NULL("Preview records property", PreviewProperty);
	using FRecords = TMap<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>;
	FRecords& Records = *RecordsProperty->ContainerPtrToValuePtr<FRecords>(PartitionActor);
	FRecords& PreviewRecords = *PreviewProperty->ContainerPtrToValuePtr<FRecords>(PartitionActor);
	FRecords PersistentRecords;
	FRecords TransientRecords;
	TArray<UPCGComponentBase*> PreviewOriginals;
	const TArray<UClass*> ComponentClasses = { UPCGComponent::StaticClass(), UPCGComponentLite::StaticClass() };
	for (UClass* ComponentClass : ComponentClasses)
	{
		UPCGComponentBase* Original = NewObject<UPCGComponentBase>(Originals.Actor, ComponentClass);
		UPCGComponentBase* Local = NewObject<UPCGComponentBase>(PartitionActor, ComponentClass);
		Records.Emplace(Local, Original);
		PersistentRecords.Emplace(Local, Original);

		UPCGComponentBase* TransientOriginal = NewObject<UPCGComponentBase>(Originals.Actor, ComponentClass);
		UPCGComponentBase* TransientLocal = NewObject<UPCGComponentBase>(PartitionActor, ComponentClass, NAME_None, RF_Transient);
		Records.Emplace(TransientLocal, TransientOriginal);
		TransientRecords.Emplace(TransientLocal, TransientOriginal);

		UPCGComponentBase* PreviewOriginal = NewObject<UPCGComponentBase>(Originals.Actor, ComponentClass);
		PreviewOriginal->SetEditingMode(EPCGEditorDirtyMode::Preview, EPCGEditorDirtyMode::LoadAsPreview);
		UPCGComponentBase* PreviewLocal = NewObject<UPCGComponentBase>(PartitionActor, ComponentClass);
		PreviewRecords.Emplace(PreviewLocal, PreviewOriginal);
		PreviewOriginals.Add(PreviewOriginal);
	}

	for (bool bKeepPreviewRecords : { true, false })
	{
		if (!bKeepPreviewRecords)
		{
			for (UPCGComponentBase* Original : PreviewOriginals)
			{
				Original->SetEditingMode(EPCGEditorDirtyMode::Normal, EPCGEditorDirtyMode::Normal);
			}
		}

		TArray<uint8> Bytes;
		FObjectWriter Writer(Bytes);
		Writer.SetIsPersistent(true);
		Writer.SetPortFlags(PPF_ForceTaggedSerialization);
		PartitionActor->Serialize(Writer);
		UTEST_FALSE("Save succeeded", Writer.IsError());
		UTEST_EQUAL("Active records restored after save", Records.Num(), 4);
		UTEST_EQUAL("Preview records retained in memory", PreviewRecords.Num(), 2);
		for (const TPair<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>& Record : TransientRecords)
		{
			UTEST_TRUE("Transient record restored", Records.FindRef(Record.Key) == Record.Value);
		}
		for (const TPair<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>& Record : PreviewRecords)
		{
			UTEST_FALSE("Preview record removed from active map", Records.Contains(Record.Key));
		}

		APCGPartitionActor* ReloadedActor = NewObject<APCGPartitionActor>();
		FObjectReader Reader(Bytes);
		Reader.SetIsPersistent(true);
		Reader.SetPortFlags(PPF_ForceTaggedSerialization);
		ReloadedActor->Serialize(Reader);
		UTEST_FALSE("Load succeeded", Reader.IsError());
		const FRecords& ReloadedRecords = *RecordsProperty->ContainerPtrToValuePtr<FRecords>(ReloadedActor);
		UTEST_EQUAL("Saved record count", ReloadedRecords.Num(), bKeepPreviewRecords ? 4 : 2);
		for (const TPair<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>& Record : PersistentRecords)
		{
			UTEST_TRUE("Persistent record saved", ReloadedRecords.FindRef(Record.Key) == Record.Value);
		}
		for (const TPair<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>& Record : TransientRecords)
		{
			UTEST_FALSE("Transient record excluded", ReloadedRecords.Contains(Record.Key));
		}
		for (const TPair<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>& Record : PreviewRecords)
		{
			UTEST_EQUAL("Preview record eligibility", ReloadedRecords.Contains(Record.Key), bKeepPreviewRecords);
			if (bKeepPreviewRecords)
			{
				UTEST_TRUE("Preview original saved", ReloadedRecords.FindRef(Record.Key) == Record.Value);
			}
		}
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionHierarchicalTogglePathTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.HierarchicalGenerationToggleTakesThePartitionFlagPath", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionHierarchicalTogglePathTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
	UPCGGraph* Graph = Harness.MakeHierarchicalGraph(3);
	UTEST_NOT_NULL("Hierarchical graph", Graph);
	Harness.AssignGraph(Lite, Graph);

	UTEST_TRUE("Generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Lite);
	UTEST_NOT_NULL("Partitioned generation", PartitionActor);

	// The partition flag change of the legacy component re-registers on the spot and regenerates without going through the refresh.
	// The graph policy change takes the same path: a disabled refresh does not hold it back.
	const bool bRefreshWasDisabled = PCGSystemSwitches::CVarGlobalDisableRefresh.GetValueOnGameThread();
	PCGSystemSwitches::CVarGlobalDisableRefresh->Set(true, ECVF_SetByCode);
	ON_SCOPE_EXIT { PCGSystemSwitches::CVarGlobalDisableRefresh->Set(bRefreshWasDisabled, ECVF_SetByCode); };

	UTEST_TRUE("Hierarchical generation disabled", SetHierarchicalGeneration(Graph, /*bEnabled=*/false, EPCGHiGenGrid::Grid256, /*bNotify=*/true));
	UTEST_FALSE("No longer partitioned", Lite->IsPartitioned());
	UTEST_TRUE("Local removed on the spot", PartitionActor->GetLocalComponentBase(Lite) == nullptr);
	UTEST_EQUAL("Mapping removed on the spot", Harness.CountMappedPartitionActors(Lite), 0);
	UTEST_FALSE("Generated state released on the spot", Lite->GetExecutionState().IsGenerated());
	UTEST_TRUE("Regeneration completed", Harness.TickUntilIdle());
	UTEST_TRUE("Regenerated on the original", Lite->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Original output", CountOutputPoints(Lite), 3);

	UTEST_TRUE("Hierarchical generation enabled", SetHierarchicalGeneration(Graph, /*bEnabled=*/true, EPCGHiGenGrid::Grid256, /*bNotify=*/true));
	UTEST_TRUE("Partitioned again", Lite->IsPartitioned());
	UTEST_TRUE("Same partition actor mapped on the spot", Harness.GetSinglePartitionActor(Lite) == PartitionActor);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Lite);
	UTEST_NOT_NULL("Local recreated on the spot", Local);
	UTEST_EQUAL("Original output released on the spot", CountOutputPoints(Lite), 0);
	UTEST_TRUE("Regeneration completed", Harness.TickUntilIdle());
	UTEST_TRUE("Local generated", Local->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Local output", CountOutputPoints(Local), 3);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionGraphSwapTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.GraphSwapChangesPartitionState", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionGraphSwapTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
	UPCGGraph* FlatGraph = MakePointsGraph(2);
	UPCGGraph* HierarchicalGraph = Harness.MakeHierarchicalGraph(3);
	UTEST_NOT_NULL("Hierarchical graph", HierarchicalGraph);
	Harness.AssignGraph(Lite, FlatGraph);

	UTEST_TRUE("Generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	UTEST_FALSE("Not partitioned", Lite->IsPartitioned());
	UTEST_EQUAL("Original output", CountOutputPoints(Lite), 2);

	// Assigning a graph that uses hierarchical generation partitions the component on the spot, as the flag change does.
	Lite->SetGraphInterface(HierarchicalGraph);
	UTEST_TRUE("Partitioned by the new graph", Lite->IsPartitioned());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Lite);
	UTEST_NOT_NULL("Mapped on the spot", PartitionActor);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Lite);
	UTEST_NOT_NULL("Local created on the spot", Local);
	UTEST_EQUAL("Original output released on the spot", CountOutputPoints(Lite), 0);
	UTEST_TRUE("Regeneration completed", Harness.TickUntilIdle());
	UTEST_TRUE("Local kept by the refresh the same change requested", PartitionActor->GetLocalComponentBase(Lite) == Local);
	UTEST_TRUE("Local generated", Local->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Local output", CountOutputPoints(Local), 3);

	Lite->SetGraphInterface(FlatGraph);
	UTEST_FALSE("No longer partitioned", Lite->IsPartitioned());
	UTEST_TRUE("Local removed on the spot", PartitionActor->GetLocalComponentBase(Lite) == nullptr);
	UTEST_EQUAL("Mapping removed on the spot", Harness.CountMappedPartitionActors(Lite), 0);
	UTEST_TRUE("Regeneration completed", Harness.TickUntilIdle());
	UTEST_TRUE("Regenerated on the original", Lite->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Original output", CountOutputPoints(Lite), 2);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentPartitionRepeatedToggleTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.RepeatedHierarchicalGenerationTogglePreservesResources", PCGTestsCommon::TestFlags)

bool FPCGComponentPartitionRepeatedToggleTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	// Graph change detection must compare against the compiler used by generation, as it does in the editor.
	FWorldContext& EditorWorldContext = GEditor->GetEditorWorldContext();
	UWorld* PreviousEditorWorld = EditorWorldContext.World();
	EditorWorldContext.SetCurrentWorld(Harness.World);
	ON_SCOPE_EXIT { EditorWorldContext.SetCurrentWorld(PreviousEditorWorld); };

	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags = RF_Transient;
	APCGVolumeLite* Volume = Harness.World->SpawnActor<APCGVolumeLite>(SpawnParams);
	UTEST_NOT_NULL("Lite volume", Volume);
	UActorFactory::CreateBrushForVolumeActor(Volume, NewObject<UCubeBuilder>());
	Volume->SetActorLocation(CellCenter);
	UPCGComponentLite* Lite = CastChecked<UPCGComponentLite>(Volume->GetPCGComponentBase());
	Harness.Components.Add(Lite);
	UPCGGraph* Graph = MakeMeshGraph();
	UTEST_TRUE("Hierarchical generation initially disabled", SetHierarchicalGeneration(Graph, false, EPCGHiGenGrid::Grid256, false));
	Harness.AssignGraph(Lite, Graph);
	UTEST_TRUE("Initial generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Initial generation completed", Harness.TickUntilIdle());
	UInstancedStaticMeshComponent* InitialMesh = FindSpawnedMeshComponent(Lite);
	UTEST_NOT_NULL("Initial mesh", InitialMesh);
	UTEST_TRUE("Initial mesh belongs to the volume", InitialMesh->GetOwner() == Volume);

	for (int32 Cycle = 0; Cycle < 3; ++Cycle)
	{
		UTEST_TRUE("Hierarchical generation enabled", SetHierarchicalGeneration(Graph, true, EPCGHiGenGrid::Grid256, true));
		UTEST_TRUE("Partitioned generation completed", Harness.TickUntilIdle());
		APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Lite);
		UTEST_NOT_NULL("Partition actor mapped", PartitionActor);
		UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Lite);
		UTEST_NOT_NULL("Local component", Local);
		UTEST_TRUE("Local generated", Local->GetExecutionState().IsGenerated());
		UInstancedStaticMeshComponent* LocalMesh = FindSpawnedMeshComponent(Local);
		UTEST_NOT_NULL("Local mesh", LocalMesh);
		UTEST_TRUE("Local mesh belongs to the partition actor", LocalMesh->GetOwner() == PartitionActor);
		UTEST_EQUAL("Local instance count", LocalMesh->GetInstanceCount(), 1);
		UTEST_EQUAL("Original resources released", CountManagedResources(Lite), 0);
		UTEST_NULL("No mesh remains on the volume", Volume->FindComponentByClass<UInstancedStaticMeshComponent>());

		UTEST_TRUE("Hierarchical generation disabled", SetHierarchicalGeneration(Graph, false, EPCGHiGenGrid::Grid256, true));
		UTEST_TRUE("Non-partitioned generation completed", Harness.TickUntilIdle());
		UTEST_EQUAL("Partition mapping removed", Harness.CountMappedPartitionActors(Lite), 0);
		UTEST_TRUE("Local component removed", PartitionActor->GetLocalComponentBase(Lite) == nullptr);
		UTEST_TRUE("Original generated", Lite->GetExecutionState().IsGenerated());
		UInstancedStaticMeshComponent* OriginalMesh = FindSpawnedMeshComponent(Lite);
		UTEST_NOT_NULL("Original mesh", OriginalMesh);
		UTEST_TRUE("Original mesh belongs to the volume", OriginalMesh->GetOwner() == Volume);
		UTEST_EQUAL("Original instance count", OriginalMesh->GetInstanceCount(), 1);
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteCancelTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.CancelExecutingLocalsAndRecover", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteCancelTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGPartitionedComponentLiteTestProbe* Original = Harness.AddComponent<UPCGPartitionedComponentLiteTestProbe>(Harness.SpawnActorAt(CellBorder));
	const TSharedRef<FControlledInputElement> Input = MakeShared<FControlledInputElement>();
	Original->InputElementOverride = Input;
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(3));
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Both locals executing", Harness.TickUntil([&Input]() { return Input->ExecutedSources.Num() == 2; }));
	UTEST_EQUAL("Original has no unbounded work", Original->NumExecutions, 0);
	UTEST_TRUE("Locals mark original in progress", Original->IsGenerationInProgress());
	const TArray<UPCGComponentBase*> Locals = Harness.GetLocalComponents(Original);
	UTEST_EQUAL("Two locals", Locals.Num(), 2);
	for (UPCGComponentBase* Local : Locals)
	{
		UTEST_TRUE("Local executing", Local->IsGenerationInProgress());
		UTEST_FALSE("Generating partition actor cannot be deleted", CastChecked<APCGPartitionActor>(Local->GetOwner())->IsSafeForDeletion());
	}

	Original->CancelGeneration();
	UTEST_FALSE("Original cancelled", Original->IsGenerating());
	UTEST_FALSE("Original progress cleared", Original->IsGenerationInProgress());
	for (UPCGComponentBase* Local : Locals)
	{
		UTEST_FALSE("Local cancelled", Local->IsGenerating());
		UTEST_FALSE("Local progress cleared", Local->IsGenerationInProgress());
		UTEST_FALSE("No local output committed", Local->bGenerated);
		UTEST_TRUE("Idle partition actor safe for deletion", CastChecked<APCGPartitionActor>(Local->GetOwner())->IsSafeForDeletion());
	}
	UTEST_TRUE("Cancelled work drained", Harness.TickUntilIdle());
	UTEST_EQUAL("One abort per original and local", Harness.GenerationStatuses.Num(), 3);
	for (EPCGGenerationStatus Status : Harness.GenerationStatuses)
	{
		UTEST_TRUE("Only aborts reported", Status == EPCGGenerationStatus::Aborted);
	}

	Input->bHoldExecution = false;
	UTEST_TRUE("Recovery accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Recovery completed", Harness.TickUntilIdle());
	UTEST_TRUE("Original completed", Original->bGenerated);
	for (UPCGComponentBase* Local : Locals)
	{
		UTEST_TRUE("Local completed", Local->bGenerated);
		UTEST_EQUAL("Local output restored", CountOutputPoints(Local), 3);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteCleanupOptionsTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.CleanupOptions", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteCleanupOptionsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	for (bool bImmediate : { false, true })
	{
		for (bool bRelease : { false, true })
		{
			for (bool bIncludeLocals : { false, true })
			{
				FHarness Harness;
				UPCGComponentLite* Original = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
				UPCGGraph* Graph = MakeMeshGraph();
				UTEST_TRUE("Hierarchical graph", SetHierarchicalGeneration(Graph, true, EPCGHiGenGrid::Grid256, false));
				Harness.AssignGraph(Original, Graph);
				UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
				UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
				APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Original);
				UTEST_NOT_NULL("Partition actor", PartitionActor);
				UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Original);
				UTEST_NOT_NULL("Local", Local);
				const TWeakObjectPtr<UInstancedStaticMeshComponent> Mesh = FindSpawnedMeshComponent(Local);
				UTEST_TRUE("Local mesh", Mesh.IsValid());

				IPCGGraphExecutionState::FCleanupParams Params;
				Params.bImmediate = bImmediate;
				Params.bReleaseManagedResources = bRelease;
				Params.bCleanupLocalSources = bIncludeLocals;
				if (!bImmediate && !bIncludeLocals)
				{
					AddExpectedMessage(TEXT("bCleanupLocalSources=false"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
				}
				Original->GetExecutionState().Cleanup(Params);
				UTEST_TRUE("Cleanup completed", Harness.TickUntilIdle());
				const bool bLocalRemoved = bRelease && (bIncludeLocals || !bImmediate);
				UTEST_EQUAL("Local mapping follows cleanup options", PartitionActor->GetLocalComponentBase(Original) == nullptr, bLocalRemoved);
				UTEST_EQUAL("Local resource lifetime follows cleanup options", Mesh.IsValid(), !bLocalRemoved);
				UTEST_EQUAL("Original generated state follows release", Original->bGenerated, !bRelease);
				if (!bLocalRemoved)
				{
					UTEST_TRUE("Retained local remains generated", Local->bGenerated);
					UTEST_EQUAL("Retained resource", CountManagedResources(Local), 1);
				}
			}
		}
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteGenerationOptionsTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.OriginalOnlyGenerationAndLocalRefresh", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteGenerationOptionsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGPartitionedComponentLiteTestProbe* Original = Harness.AddComponent<UPCGPartitionedComponentLiteTestProbe>(Harness.SpawnActorAt(CellCenter));
	Harness.AssignGraph(Original, Harness.MakeCrossGridGraph(3));
	IPCGGraphExecutionState::FGenerateParams Params;
	Params.bGenerateLocalSources = false;
	UTEST_TRUE("Original-only generation accepted", Original->GetExecutionState().Generate(Params) != InvalidPCGTaskId);
	UTEST_TRUE("Original-only generation completed", Harness.TickUntilIdle());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Original);
	UTEST_NOT_NULL("Partition actor mapped", PartitionActor);
	UPCGPartitionedComponentLiteTestProbe* Local = Cast<UPCGPartitionedComponentLiteTestProbe>(PartitionActor->GetLocalComponentBase(Original));
	UTEST_NOT_NULL("Local", Local);
	UTEST_EQUAL("Only unbounded work ran", Original->NumExecutions, 1);
	UTEST_EQUAL("Bounded work excluded", Local->NumExecutions, 0);
	UTEST_FALSE("Local not generated", Local->bGenerated);

	UTEST_TRUE("Full generation accepted", Generate(Original, true) != InvalidPCGTaskId);
	UTEST_TRUE("Full generation completed", Harness.TickUntilIdle());
	UTEST_EQUAL("Local output", CountOutputPoints(Local), 3);
	const int32 OriginalExecutions = Original->NumExecutions;
	const int32 LocalExecutions = Local->NumExecutions;
	Local->DirtyGenerated();
	Local->Refresh();
	UTEST_TRUE("Local refresh drained", Harness.TickUntilIdle());
	UTEST_EQUAL("Local does not regenerate independently", Local->NumExecutions, LocalExecutions);
	UTEST_EQUAL("Local refresh does not run original", Original->NumExecutions, OriginalExecutions);
	UTEST_TRUE("Local remains stale until original regenerates", Local->bDirtyGenerated);
	UTEST_TRUE("Original generation accepted", Generate(Original, true) != InvalidPCGTaskId);
	UTEST_TRUE("Original generation completed", Harness.TickUntilIdle());
	UTEST_EQUAL("Local regenerated through original", Local->NumExecutions, LocalExecutions + 1);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLitePerPinLifecycleTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.PerPinOutputLifecycle", PCGTestsCommon::TestFlags)

bool FPCGPartitionLitePerPinLifecycleTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Original = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(1));
	const FString Key = TEXT("TestRetainedPin");
	FPCGDataCollection Data;
	UPCGParamData* ParamData = NewObject<UPCGParamData>();
	Data.TaggedData.Emplace_GetRef().Data = ParamData;
	Original->StoreOutputDataForPin(Key, Data);
	UTEST_TRUE("Data retained", ParamData->HasUsage(EPCGDataUsage::ComponentPerPinOutputData));
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_NULL("Schedule clears old pins", Original->RetrieveOutputDataForPin(Key));
	UTEST_FALSE("Schedule releases old pin usage", ParamData->HasUsage(EPCGDataUsage::ComponentPerPinOutputData));
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Original);
	UTEST_NOT_NULL("Partition actor", PartitionActor);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Original);
	UTEST_NOT_NULL("Local", Local);
	Local->StoreOutputDataForPin(Key, Data);
	UTEST_TRUE("Local data retained", ParamData->HasUsage(EPCGDataUsage::ComponentPerPinOutputData));
	UTEST_TRUE("Cleanup accepted", Cleanup(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Cleanup completed", Harness.TickUntilIdle());
	UTEST_FALSE("Cleanup releases local pin usage", ParamData->HasUsage(EPCGDataUsage::ComponentPerPinOutputData));
	UTEST_TRUE("Local removed", PartitionActor->GetLocalComponentBase(Original) == nullptr);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteReplacementTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.ObjectReplacementRemapsLocal", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteReplacementTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Original = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(2));
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Original);
	UTEST_NOT_NULL("Partition actor", PartitionActor);
	UPCGComponentBase* OldLocal = PartitionActor->GetLocalComponentBase(Original);
	UTEST_NOT_NULL("Old local", OldLocal);
	UPCGComponentLite* Replacement = NewObject<UPCGComponentLite>(PartitionActor);
	Replacement->MarkAsLocalComponent();
	Replacement->SetGenerationGridSize(GridSize);
	Replacement->SynchronizeFromOriginal(Original);
	const TMap<UObject*, UObject*> Replacements = { { OldLocal, Replacement } };
	FCoreUObjectDelegates::OnObjectsReplaced.Broadcast(Replacements);
	UTEST_TRUE("Original lookup remapped", PartitionActor->GetLocalComponentBase(Original) == Replacement);
	UTEST_TRUE("Replacement resolves original", Replacement->GetOriginalComponentBase() == Original);
	UTEST_NULL("Old local forgotten", PartitionActor->GetOriginalComponentBase(OldLocal));
	UTEST_TRUE("Cell lookup remapped", Original->GetExecutionState().GetLocalSource(Original->GetGridDescriptor(GridSize), PartitionActor->GetGridCoord()) == Replacement);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteActorDataTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.ActorDataFiltersLocals", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteActorDataTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Upstream = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellBorder));
	Upstream->GetOwner()->Tags.Add(UpstreamTag);
	Harness.AssignGraph(Upstream, Harness.MakeHierarchicalGraph(3));
	UTEST_TRUE("Upstream accepted", Generate(Upstream) != InvalidPCGTaskId);
	UTEST_TRUE("Upstream completed", Harness.TickUntilIdle());
	UTEST_EQUAL("Two upstream locals", Harness.GetLocalComponents(Upstream).Num(), 2);
	for (bool bOverlap : { false, true })
	{
		for (EPCGHiGenGrid AllowedGrid : { EPCGHiGenGrid::Grid256, EPCGHiGenGrid::Grid128 })
		{
			AActor* ConsumerActor = Harness.SpawnActor({}, FVector(100.0));
			ConsumerActor->SetActorLocation(CellBorder - FVector(250.0, 0.0, 0.0));
			UPCGComponentLite* Consumer = Harness.AddComponent<UPCGComponentLite>(ConsumerActor);
			Harness.AssignGraph(Consumer, MakeComponentOutputGraph(bOverlap, AllowedGrid));
			UTEST_TRUE("Consumer accepted", Generate(Consumer) != InvalidPCGTaskId);
			UTEST_TRUE("Consumer completed", Harness.TickUntilIdle());
			const int32 ExpectedLocals = AllowedGrid == EPCGHiGenGrid::Grid256 ? (bOverlap ? 1 : 2) : 0;
			UTEST_EQUAL("Output comes only from matching locals", CountOutputPoints(Consumer), ExpectedLocals * 3);
			UTEST_EQUAL("One data item per selected cell", Consumer->GetGeneratedGraphOutput().TaggedData.Num(), ExpectedLocals);
		}
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteRegionalRefreshTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.RegionalDependencyRefresh", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteRegionalRefreshTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	AActor* UpstreamActor = Harness.SpawnActor({ UpstreamTag }, FVector(100.0));
	UpstreamActor->SetActorLocation(CellBorder - FVector(250.0, 0.0, 0.0));
	UPCGComponentLite* Upstream = Harness.AddComponent<UPCGComponentLite>(UpstreamActor);
	Harness.AssignGraph(Upstream, MakePointsGraph(3));
	UTEST_TRUE("Upstream accepted", Generate(Upstream) != InvalidPCGTaskId);
	UTEST_TRUE("Upstream completed", Harness.TickUntilIdle());
	UPCGPartitionedComponentLiteTestProbe* Downstream = Harness.AddComponent<UPCGPartitionedComponentLiteTestProbe>(Harness.SpawnActorAt(CellBorder));
	UPCGGraph* Graph = MakeComponentOutputGraph(true, EPCGHiGenGrid::Unbounded);
	UTEST_TRUE("Hierarchical graph", SetHierarchicalGeneration(Graph, true, EPCGHiGenGrid::Grid256, false));
	Harness.AssignGraph(Downstream, Graph);
	UTEST_TRUE("Downstream accepted", Generate(Downstream) != InvalidPCGTaskId);
	UTEST_TRUE("Downstream completed", Harness.TickUntilIdle());
	const TArray<UPCGComponentBase*> Locals = Harness.GetLocalComponents(Downstream);
	UTEST_EQUAL("Two downstream cells", Locals.Num(), 2);
	TMap<UPCGComponentBase*, int32> Executions;
	for (UPCGComponentBase* Local : Locals)
	{
		Executions.Add(Local, CastChecked<UPCGPartitionedComponentLiteTestProbe>(Local)->NumExecutions);
	}
	Harness.AssignGraph(Upstream, MakePointsGraph(5));
	UTEST_EQUAL("Upstream changed", CountOutputPoints(Upstream), 5);
	for (UPCGComponentBase* Local : Locals)
	{
		const bool bAffected = Local->GetExecutionState().GetBounds().Intersect(Upstream->GetExecutionState().GetBounds());
		UTEST_EQUAL("Only overlapping cell regenerated", CastChecked<UPCGPartitionedComponentLiteTestProbe>(Local)->NumExecutions, Executions[Local] + (bAffected ? 1 : 0));
		UTEST_EQUAL("Overlapping cell receives new output", CountOutputPoints(Local), bAffected ? 5 : 0);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteChangedBoundsTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.AccumulatedChangedBounds", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteChangedBoundsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	IConsoleVariable* LocalRefresh = IConsoleManager::Get().FindConsoleVariable(TEXT("pcg.EnableLocalRefreshForPCGComponentDependencies"));
	UTEST_NOT_NULL("Local refresh switch", LocalRefresh);
	const bool bWasEnabled = LocalRefresh->GetBool();
	ON_SCOPE_EXIT { LocalRefresh->Set(bWasEnabled, ECVF_SetByCode); };
	LocalRefresh->Set(true, ECVF_SetByCode);
	UPCGPartitionedComponentLiteTestProbe* Original = Harness.AddComponent<UPCGPartitionedComponentLiteTestProbe>(Harness.SpawnActorAt(CellBorder));
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(1));
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	const TArray<UPCGComponentBase*> Locals = Harness.GetLocalComponents(Original);
	UTEST_EQUAL("Two local cells", Locals.Num(), 2);
	UTEST_FALSE("Completion resets accumulated bounds", Original->AccumulateChangedBounds().GetValue().IsValid != 0);
	FBox ExpectedBounds(ForceInit);
	for (UPCGComponentBase* Local : Locals)
	{
		const FBox LocalBounds = Local->GetExecutionState().GetTotalBounds();
		ExpectedBounds += LocalBounds;
		UTEST_TRUE("Local reports its total bounds", CastChecked<UPCGPartitionedComponentLiteTestProbe>(Local)->AccumulateChangedBounds().GetValue().Equals(LocalBounds));
		UTEST_TRUE("Original accumulates only changed cells", Original->AccumulateChangedBounds().GetValue().Equals(ExpectedBounds));
	}
	Original->ResetChangedBounds();
	UTEST_FALSE("Explicit reset clears union", Original->AccumulateChangedBounds().GetValue().IsValid != 0);
	LocalRefresh->Set(false, ECVF_SetByCode);
	UTEST_FALSE("Disabled optimization requests whole-bounds fallback", Original->AccumulateChangedBounds().IsSet());
	UTEST_FALSE("Disabled optimization also applies to locals", CastChecked<UPCGPartitionedComponentLiteTestProbe>(Locals[0])->AccumulateChangedBounds().IsSet());
	LocalRefresh->Set(true, ECVF_SetByCode);
	UPCGPartitionedComponentLiteTestProbe* NoGraph = Harness.AddComponent<UPCGPartitionedComponentLiteTestProbe>(Harness.SpawnActorAt(CellCenter));
	UTEST_FALSE("Missing graph requests whole-bounds fallback", NoGraph->AccumulateChangedBounds().IsSet());
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteSpawnTagsTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.SpawnActorInheritsOriginalTags", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteSpawnTagsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	const FName OriginalTag("OriginalOwnerTag");
	const FName PartitionTag("PartitionOwnerTag");
	const FName SpawnedTag("SpawnedActorTag");
	UPCGComponentLite* Original = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
	Original->GetOwner()->Tags.Add(OriginalTag);
	UPCGGraph* Graph = NewObject<UPCGGraph>();
	UPCGNode* Points = PCGTestsCommon::AddCreatePointsNode(Graph, { FTransform(CellCenter) });
	UPCGSpawnActorSettings* Settings = nullptr;
	UPCGNode* Spawn = Graph->AddNodeOfType<UPCGSpawnActorSettings>(Settings);
	Settings->Option = EPCGSpawnActorOption::NoMerging;
	Settings->AttachOptions = EPCGAttachOptions::Attached;
	Settings->bInheritActorTags = true;
	Settings->TagsToAddOnActors.Add(SpawnedTag);
	Settings->SetTemplateActorClass(AActor::StaticClass());
	Graph->AddEdge(Points, PCGPinConstants::DefaultOutputLabel, Spawn, PCGPinConstants::DefaultInputLabel);
	Graph->AddEdge(Spawn, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
	UTEST_TRUE("Hierarchical graph", SetHierarchicalGeneration(Graph, true, EPCGHiGenGrid::Grid256, false));
	Harness.AssignGraph(Original, Graph);
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Original);
	UTEST_NOT_NULL("Partition actor", PartitionActor);
	PartitionActor->Tags.Add(PartitionTag);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	int32 SpawnedCount = 0;
	for (TActorIterator<AActor> It(Harness.World); It; ++It)
	{
		if (It->Tags.Contains(SpawnedTag))
		{
			++SpawnedCount;
			UTEST_TRUE("Spawned actor inherits original owner tag", It->Tags.Contains(OriginalTag));
			UTEST_FALSE("Spawned actor does not inherit partition owner tag", It->Tags.Contains(PartitionTag));
		}
	}
	UTEST_EQUAL("One spawned actor", SpawnedCount, 1);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteClearLinkTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.ClearLinkTransfersAllCells", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteClearLinkTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Original = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellBorder));
	UPCGComponentLite* Other = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellBorder));
	UPCGGraph* Graph = MakeMeshGraph();
	UTEST_TRUE("Hierarchical graph", SetHierarchicalGeneration(Graph, true, EPCGHiGenGrid::Grid256, false));
	Harness.AssignGraph(Original, Graph);
	Harness.AssignGraph(Other, Graph);
	UTEST_TRUE("Original accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Other accepted", Generate(Other) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	const TArray<UPCGComponentBase*> Locals = Harness.GetLocalComponents(Original);
	UTEST_EQUAL("Two cells", Locals.Num(), 2);
	TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>> Meshes;
	for (UPCGComponentBase* Local : Locals)
	{
		UInstancedStaticMeshComponent* Mesh = FindSpawnedMeshComponent(Local);
		UTEST_NOT_NULL("Local mesh", Mesh);
		Meshes.Add(Mesh);
	}
	AActor* Stamp = Original->ClearPCGLink(FPCGMoveResourceParams());
	UTEST_NOT_NULL("Stamp created", Stamp);
	UTEST_TRUE("Cleanup completed", Harness.TickUntilIdle());
	UTEST_FALSE("Original generated state cleared", Original->bGenerated);
	UTEST_EQUAL("Original locals removed", Harness.GetLocalComponents(Original).Num(), 0);
	for (const TWeakObjectPtr<UInstancedStaticMeshComponent>& Mesh : Meshes)
	{
		UTEST_TRUE("Transferred mesh survives cleanup", Mesh.IsValid());
		UTEST_TRUE("Mesh moved to stamp hierarchy", Mesh->GetOwner() == Stamp || Mesh->GetOwner()->IsAttachedTo(Stamp));
		UTEST_EQUAL("Transferred instance preserved", Mesh->GetInstanceCount(), 1);
	}
	UTEST_EQUAL("Other original retains both cells", Harness.GetLocalComponents(Other).Num(), 2);
	for (UPCGComponentBase* Local : Harness.GetLocalComponents(Other))
	{
		UTEST_TRUE("Other local still generated", Local->bGenerated);
		UTEST_NOT_NULL("Other mesh preserved", FindSpawnedMeshComponent(Local));
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteSpatialInputTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.OriginalSpatialInputAndBounds", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteSpatialInputTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Original = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellBorder));
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(1));
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	const FBox OriginalBounds(CellBorder - Extent, CellBorder + Extent);
	UTEST_TRUE("Original bounds", Original->GetExecutionState().GetBounds().Equals(OriginalBounds));
	FPCGGetDataFunctionRegistry Registry;
	const TArray<UPCGComponentBase*> Locals = Harness.GetLocalComponents(Original);
	UTEST_EQUAL("Two local cells", Locals.Num(), 2);
	for (UPCGComponentBase* Local : Locals)
	{
		APCGPartitionActor* PartitionActor = CastChecked<APCGPartitionActor>(Local->GetOwner());
		UTEST_TRUE("Local resolves original transform", Local->GetExecutionState().GetOriginalTransform().Equals(FTransform(CellBorder)));
		UTEST_TRUE("Local transform belongs to partition actor", Local->GetExecutionState().GetTransform().Equals(PartitionActor->GetActorTransform()));
		UTEST_TRUE("Local resolves original bounds", Local->GetExecutionState().GetOriginalBounds().Equals(OriginalBounds));
		UTEST_TRUE("Original local-space bounds", Local->GetExecutionState().GetOriginalLocalSpaceBounds().Equals(FBox(-Extent, Extent)));
		const UPCGSpatialData* OriginalData = Cast<UPCGSpatialData>(Local->GetOriginalSelfData());
		UTEST_NOT_NULL("Original spatial input", OriginalData);
		UTEST_TRUE("Original self data is not clipped to one cell", OriginalData->GetBounds().Equals(OriginalBounds));
		FPCGGetDataFunctionRegistryParams Params;
		Params.Source = Local;
		FPCGGetDataFunctionRegistryOutput Output;
		UTEST_EQUAL("Partition input produced", Registry.GetDataFromActor(nullptr, Params, PartitionActor, Output), 1);
		const UPCGSpatialData* Spatial = Cast<UPCGSpatialData>(Output.Collection.TaggedData[0].Data);
		UTEST_NOT_NULL("Partition spatial input", Spatial);
		UTEST_TRUE("Input clipped to original and cell", Spatial->GetBounds().Equals(PartitionActor->GetFixedBounds().Overlap(OriginalBounds)));
		UPCGComponentLite* Orphan = NewObject<UPCGComponentLite>(PartitionActor);
		Orphan->MarkAsLocalComponent();
		UTEST_NULL("Missing original has no original self data", Orphan->GetOriginalSelfData());
		UTEST_TRUE("Missing original transform falls back to local", Orphan->GetExecutionState().GetOriginalTransform().Equals(PartitionActor->GetActorTransform()));
		UTEST_TRUE("Missing original bounds fall back to local", Orphan->GetExecutionState().GetOriginalBounds().Equals(Orphan->GetExecutionState().GetBounds()));
		Params.Source = Orphan;
		Output.Collection.Reset();
		UTEST_EQUAL("Orphan still provides cell volume", Registry.GetDataFromActor(nullptr, Params, PartitionActor, Output), 1);
		Spatial = Cast<UPCGSpatialData>(Output.Collection.TaggedData[0].Data);
		UTEST_NOT_NULL("Orphan spatial input", Spatial);
		UTEST_TRUE("Absent original leaves whole cell", Spatial->GetBounds().Equals(PartitionActor->GetFixedBounds()));
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteParametersTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.ParameterOverridesSynchronize", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteParametersTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Original = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
	UPCGGraph* Graph = Harness.MakeHierarchicalGraph(1);
	const FName ParameterName("PartitionParameter");
	Graph->UpdateUserParametersStruct([ParameterName](FInstancedPropertyBag& UserParameters)
	{
		UserParameters.AddProperty(ParameterName, EPropertyBagPropertyType::Int32);
	});
	Graph->SetGraphParameter<int32>(ParameterName, 7);
	Harness.AssignGraph(Original, Graph);
	Original->GetGraphInstance()->SetGraphParameter<int32>(ParameterName, 42);
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Original);
	UTEST_NOT_NULL("Partition actor", PartitionActor);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Original);
	UTEST_NOT_NULL("Local", Local);
	for (int32 ExpectedValue : { 42, 91 })
	{
		Original->GetGraphInstance()->SetGraphParameter<int32>(ParameterName, ExpectedValue);
		Local->SynchronizeFromOriginal(Original);
		const TValueOrError<int32, EPropertyBagResult> Value = Local->GetGraphInstance()->GetGraphParameter<int32>(ParameterName);
		UTEST_FALSE("Local has parameter", Value.HasError());
		UTEST_EQUAL("Local inherits current override", Value.GetValue(), ExpectedValue);
		UTEST_EQUAL("Graph default remains independent", Graph->GetGraphParameter<int32>(ParameterName).GetValue(), 7);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLitePreviewTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.EditingModePropagatesToChildren", PCGTestsCommon::TestFlags)

bool FPCGPartitionLitePreviewTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Original = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellBorder));
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(1));
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	const TArray<UPCGComponentBase*> Locals = Harness.GetLocalComponents(Original);
	UTEST_EQUAL("Two local cells", Locals.Num(), 2);
	TArray<UObject*> Children;
	for (UPCGComponentBase* Local : Locals)
	{
		Children.Add(NewObject<UPCGParamData>(Local));
	}
	for (EPCGEditorDirtyMode Mode : { EPCGEditorDirtyMode::Preview, EPCGEditorDirtyMode::Normal })
	{
		Original->SetEditingMode(Mode, Mode);
		Original->ChangeTransientState(Mode);
		for (int32 Index = 0; Index < Locals.Num(); ++Index)
		{
			UTEST_TRUE("Local editing mode propagated", Locals[Index]->GetEditingMode() == Mode);
			UTEST_EQUAL("Local transient state propagated", Locals[Index]->HasAnyFlags(RF_Transient), Mode == EPCGEditorDirtyMode::Preview);
			UTEST_EQUAL("Child transient state propagated", Children[Index]->HasAnyFlags(RF_Transient), Mode == EPCGEditorDirtyMode::Preview);
		}
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteMultipleGridsTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.MultipleBoundedGrids", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteMultipleGridsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Original = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellBorder));
	UPCGGraph* Graph = NewObject<UPCGGraph>();
	UPCGNode* Points = PCGTestsCommon::AddCreatePointsNode(Graph, { FTransform(CellBorder) });
	UPCGHiGenGridSizeSettings* FineGridSettings = nullptr;
	UPCGNode* FineGrid = Graph->AddNodeOfType<UPCGHiGenGridSizeSettings>(FineGridSettings);
	FEnumProperty* FineGridProperty = FindFProperty<FEnumProperty>(UPCGHiGenGridSizeSettings::StaticClass(), "HiGenGridSize");
	UTEST_NOT_NULL("Fine grid property", FineGridProperty);
	FineGridProperty->GetUnderlyingProperty()->SetIntPropertyValue(FineGridProperty->ContainerPtrToValuePtr<void>(FineGridSettings), static_cast<uint64>(EPCGHiGenGrid::Grid128));
	Graph->AddEdge(Points, PCGPinConstants::DefaultOutputLabel, FineGrid, PCGPinConstants::DefaultInputLabel);
	Graph->AddEdge(FineGrid, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
	UTEST_TRUE("Hierarchical graph", SetHierarchicalGeneration(Graph, true, EPCGHiGenGrid::Grid256, false));
	Harness.AssignGraph(Original, Graph);
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("All grids completed", Harness.TickUntilIdle());
	int32 CoarseCount = 0;
	int32 FineCount = 0;
	for (UPCGComponentBase* Local : Harness.GetLocalComponents(Original))
	{
		UTEST_TRUE("Every local completes before original", Local->bGenerated);
		if (Local->GetGenerationGridSize() == GridSize)
		{
			++CoarseCount;
		}
		else
		{
			UTEST_EQUAL("Fine grid size", Local->GetGenerationGridSize(), GridSize / 2);
			++FineCount;
			UTEST_EQUAL("Fine grid receives coarse output", CountOutputPoints(Local), 1);
		}
	}
	UTEST_EQUAL("Two coarse cells", CoarseCount, 2);
	UTEST_EQUAL("Four fine cells", FineCount, 4);
	UTEST_TRUE("Original completes after grid dependencies", Original->bGenerated);
	UTEST_TRUE("Cleanup accepted", Cleanup(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Cleanup completed", Harness.TickUntilIdle());
	UTEST_EQUAL("Both grid mappings removed", Harness.GetLocalComponents(Original).Num(), 0);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteHierarchyTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.HierarchyInspectionOverlap", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteHierarchyTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Original = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellBorder));
	Harness.AssignGraph(Original, Harness.MakeHierarchicalGraph(1));
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	const TArray<UPCGComponentBase*> Locals = Harness.GetLocalComponents(Original);
	UTEST_EQUAL("Two local cells", Locals.Num(), 2);
	TSet<UPCGComponentBase*> Visited;
	auto Visit = [&Visited](UPCGComponentBase* Local) { Visited.Add(Local); };
	Harness.Subsystem->ForAllOverlappingComponentsInHierarchy(Original, Visit);
	UTEST_EQUAL("Original inspection reaches both cells", Visited.Num(), 2);
	for (UPCGComponentBase* Local : Locals)
	{
		UTEST_TRUE("Lite local included", Visited.Contains(Local));
	}
	Visited.Reset();
	Harness.Subsystem->ForAllOverlappingComponentsInHierarchy(Locals[0], Visit);
	UTEST_EQUAL("Cell inspection excludes touching neighbor", Visited.Num(), 1);
	UTEST_TRUE("Cell inspects itself", Visited.Contains(Locals[0]));
	UPCGComponentLite* Orphan = NewObject<UPCGComponentLite>(Locals[0]->GetOwner());
	Orphan->MarkAsLocalComponent();
	Visited.Reset();
	Harness.Subsystem->ForAllOverlappingComponentsInHierarchy(Orphan, Visit);
	UTEST_TRUE("Missing original yields no inspected cells", Visited.IsEmpty());
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteDeadLocalTest, FPCGPartitionedComponentBaseTest, "Plugins.PCG.ComponentPartition.Lite.DeadLocalCleanup", PCGTestsCommon::TestFlags)

bool FPCGPartitionLiteDeadLocalTest::RunTest(const FString& Parameters)
{
	using namespace PCGPartitionedComponentBaseTest;
	FHarness Harness;
	UPCGComponentLite* Original = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActorAt(CellCenter));
	UPCGGraph* Graph = MakeMeshGraph();
	UTEST_TRUE("Hierarchical graph", SetHierarchicalGeneration(Graph, true, EPCGHiGenGrid::Grid256, false));
	Harness.AssignGraph(Original, Graph);
	UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Original);
	UTEST_NOT_NULL("Partition actor", PartitionActor);
	UPCGComponentBase* Local = PartitionActor->GetLocalComponentBase(Original);
	UTEST_NOT_NULL("Local", Local);
	const TWeakObjectPtr<UInstancedStaticMeshComponent> Mesh = FindSpawnedMeshComponent(Local);
	UTEST_TRUE("Local mesh", Mesh.IsValid());
	FMapProperty* RecordsProperty = FindFProperty<FMapProperty>(APCGPartitionActor::StaticClass(), "LocalToOriginalBase");
	UTEST_NOT_NULL("Records property", RecordsProperty);
	using FRecords = TMap<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>;
	FRecords& Records = *RecordsProperty->ContainerPtrToValuePtr<FRecords>(PartitionActor);
	Records[Local].Reset();
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	PartitionActor->CleanupDeadGraphInstances();
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	UTEST_FALSE("Dead record removed", Records.Contains(Local));
	UTEST_FALSE("Dead local mesh released", Mesh.IsValid());
	return true;
}

class FPCGPartitionProceduralMeshTest : public FPCGPartitionedComponentBaseTest
{
public:
	using FPCGPartitionedComponentBaseTest::FPCGPartitionedComponentBaseTest;

protected:
	template <typename SpawnerType, typename DescriptorType, typename ResourceType>
	bool TestLocalRenderRefresh(const FString& MeshPath)
	{
		using namespace PCGPartitionedComponentBaseTest;
		IConsoleVariable* Componentless = IConsoleManager::Get().FindConsoleVariable(TEXT("pcg.RuntimeGeneration.ISM.ComponentlessPrimitives"));
		UTEST_NOT_NULL("Component primitive switch", Componentless);
		const int32 PreviousValue = Componentless->GetInt();
		Componentless->Set(0, ECVF_SetByConsole);
		ON_SCOPE_EXIT { Componentless->Set(PreviousValue, ECVF_SetByConsole); };
		FHarness Harness;
		auto TickWithRendering = [&Harness]()
		{
			for (int32 Tick = 0; Tick < FHarness::MaxTicks; ++Tick)
			{
				Harness.Subsystem->Tick(FHarness::TickDeltaSeconds);
				FTSTicker::GetCoreTicker().Tick(FHarness::TickDeltaSeconds);
				Harness.World->SendAllEndOfFrameUpdates();
				if (Harness.World->Scene)
				{
					UpdateAllPrimitiveSceneInfosForScenes({ Harness.World->Scene });
				}
				FlushRenderingCommands();
				if (Harness.IsIdle())
				{
					return true;
				}
			}
			return false;
		};
		UPCGPartitionedComponentLiteTestProbe* Original = Harness.AddComponent<UPCGPartitionedComponentLiteTestProbe>(Harness.SpawnActorAt(CellCenter));
		UPCGGraph* Graph = NewObject<UPCGGraph>();
		UPCGNode* Points = PCGTestsCommon::AddCreatePointsNode(Graph, { FTransform(CellCenter), FTransform(CellCenter + FVector(100.0, 0.0, 0.0)) });
		SpawnerType* Settings = nullptr;
		UPCGNode* Spawner = Graph->AddNodeOfType<SpawnerType>(Settings);
		FPCGMeshSelectorWeightedStruct& Selector = Settings->template SetMeshSelector<FPCGMeshSelectorWeightedStruct>();
		FPCGMeshSelectorWeightedStructEntry& Entry = Selector.MeshEntries.Emplace_GetRef();
		Entry.Descriptor.InitializeAs<DescriptorType>();
		Entry.Descriptor.GetMutable<FPCGMeshDescriptorWrapperBase>().SetMeshPath(FSoftObjectPath(MeshPath));
		Settings->bSynchronousLoad = true;
		Settings->bApplyMeshBoundsToPoints = false;
		Settings->SetExecuteOnGPU(true);
		Graph->AddEdge(Points, PCGPinConstants::DefaultOutputLabel, Spawner, PCGPinConstants::DefaultInputLabel);
		Graph->AddEdge(Spawner, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
		UTEST_TRUE("Hierarchical graph", SetHierarchicalGeneration(Graph, true, EPCGHiGenGrid::Grid256, false));
		Harness.AssignGraph(Original, Graph);
		UTEST_TRUE("Generation accepted", Generate(Original) != InvalidPCGTaskId);
		UTEST_TRUE("GPU generation completed", TickWithRendering());
		APCGPartitionActor* PartitionActor = Harness.GetSinglePartitionActor(Original);
		UTEST_NOT_NULL("Partition actor", PartitionActor);
		UPCGPartitionedComponentLiteTestProbe* Local = Cast<UPCGPartitionedComponentLiteTestProbe>(PartitionActor->GetLocalComponentBase(Original));
		UTEST_NOT_NULL("Local", Local);
		ResourceType* Resource = FindManagedResource<ResourceType>(Local);
		UTEST_NOT_NULL("Local manages procedural resource", Resource);
		UTEST_TRUE("Resource belongs to local", Resource->GetOuter() == Local);
		UTEST_TRUE("Local records procedural instances", Local->AreProceduralInstancesInUse());
		UTEST_NOT_NULL("Procedural mesh", Resource->GetComponent());
		UTEST_TRUE("Mesh belongs to partition actor", Resource->GetComponent()->GetOwner() == PartitionActor);
		UTEST_EQUAL("Two instances", Resource->GetComponent()->GetNumInstances(), 2);
		const int32 Executions = Local->NumExecutions;
		Resource->GetComponent()->MarkRenderStateDirty();
		UTEST_TRUE("Render change schedules original refresh", Original->IsRefreshInProgress());
		UTEST_TRUE("Refresh completed", TickWithRendering());
		UTEST_EQUAL("Local regenerated once", Local->NumExecutions, Executions + 1);
		Resource = FindManagedResource<ResourceType>(Local);
		UTEST_NOT_NULL("Resource restored", Resource);
		UTEST_NOT_NULL("Mesh restored", Resource->GetComponent());
		UTEST_EQUAL("Instances restored", Resource->GetComponent()->GetNumInstances(), 2);
		return true;
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteISMRefreshTest, FPCGPartitionProceduralMeshTest, "Plugins.PCG.ComponentPartition.Lite.GPU.ProceduralISMRenderRefresh", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGPartitionLiteISMRefreshTest::RunTest(const FString& Parameters)
{
	const FString MeshPath = TEXT("/Engine/BasicShapes/Cube.Cube");
	const TStrongObjectPtr<UStaticMesh> Mesh(LoadObject<UStaticMesh>(nullptr, *MeshPath));
	UTEST_TRUE("Mesh loaded", Mesh.IsValid());
	FStaticMeshCompilingManager::Get().FinishCompilation({ Mesh.Get() });
	return TestLocalRenderRefresh<UPCGStaticMeshSpawnerSettings, FPCGStaticMeshDescriptorWrapper, UPCGManagedProceduralISMComponent>(MeshPath);
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPartitionLiteISKMRefreshTest, FPCGPartitionProceduralMeshTest, "Plugins.PCG.ComponentPartition.Lite.GPU.ProceduralISKMRenderRefresh", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGPartitionLiteISKMRefreshTest::RunTest(const FString& Parameters)
{
	const FString MeshPath = TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube");
	const TStrongObjectPtr<USkeletalMesh> Mesh(LoadObject<USkeletalMesh>(nullptr, *MeshPath));
	UTEST_TRUE("Mesh loaded", Mesh.IsValid());
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh.Get() });
	return TestLocalRenderRefresh<UPCGSkinnedMeshSpawnerSettings, FPCGSkinnedMeshDescriptorWrapper, UPCGManagedProceduralISKMComponent>(MeshPath);
}

#endif // WITH_EDITOR
