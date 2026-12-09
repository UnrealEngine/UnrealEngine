// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// =============================================================================
// PCG Component Partition Tests
//
// Tests for the partition seams of UPCGComponentBase (Engine/Plugins/PCG/Source/PCG/Public/PCGComponentBase.h) and the
// policies UPCGComponentLite and UPCGComponent implement for them.
//
// Covers what the base shares between the actor components for partitioned execution and that needs no world: the
// partition policy, the original lookups of a component that is not
// local, the state a local component inherits from its original, the grid descriptor and the per-pin output storage the
// grid linkages rely on. The partition actors and the dispatch to the local components need a world and are covered by
// the Plugins.PCG.ComponentPartition automation tests.
//
// Test summary:
//
// Policy:
//  - PartitionPolicy:         Lite partitions with hierarchical generation only and never on a partition actor; legacy follows its flag
//
// Queries:
//  - OriginalOfNonLocal:      a component that is not local is its own original and executes on no grid of its own
//  - GridDescriptor:          grid size and 2D flag from the graph, never runtime for an editor component
//
// Synchronization:
//  - SynchronizeFromOriginal: tags, seed and graph are shared; the legacy local also inherits the legacy input and trigger state
//
// Per-pin output:
//  - PerPinOutput:            store, replace and retrieve by resource key; clear forgets everything
// =============================================================================

#include "TestHarness.h"

#include "PCGCommon.h"
#include "PCGComponent.h"
#include "PCGComponentBase.h"
#include "PCGComponentLite.h"
#include "PCGData.h"
#include "PCGGraph.h"
#include "PCGParamData.h"
#include "PCGTestsCommon.h"
#include "Grid/PCGGridDescriptor.h"
#include "Grid/PCGPartitionActor.h"
#include "Tests/PCGComponentTestCommon.h"

#include "GameFramework/Actor.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/UnrealType.h"

using namespace PCGComponentTestCommon;

class FPCGComponentPartitionTest : public PCGTests::FPCGBaseTestWithBasicContext
{
public:
	static constexpr uint32 GridSize = 25600;

	/** Hierarchical generation has no public setter: flips the reflected property, as the details panel does. */
	static UPCGGraph* MakeGraph(bool bHierarchical)
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>();
		FBoolProperty* EnabledProperty = CastField<FBoolProperty>(UPCGGraph::StaticClass()->FindPropertyByName(TEXT("bUseHierarchicalGeneration")));
		REQUIRE(EnabledProperty != nullptr);
		EnabledProperty->SetPropertyValue_InContainer(Graph, bHierarchical);
		REQUIRE(Graph->IsHierarchicalGenerationEnabled() == bHierarchical);
		return Graph;
	}

	static FPCGDataCollection MakeCollection(int32 InNumItems)
	{
		FPCGDataCollection Collection;
		for (int32 Index = 0; Index < InNumItems; ++Index)
		{
			Collection.TaggedData.Emplace_GetRef().Data = NewObject<UPCGParamData>();
		}

		return Collection;
	}

	template <typename ComponentType>
	static TMap<TObjectPtr<ComponentType>, TSoftObjectPtr<ComponentType>>& GetRecords(APCGPartitionActor* InActor, FName InPropertyName)
	{
		FMapProperty* Property = FindFProperty<FMapProperty>(APCGPartitionActor::StaticClass(), InPropertyName);
		REQUIRE(Property != nullptr);
		return *Property->ContainerPtrToValuePtr<TMap<TObjectPtr<ComponentType>, TSoftObjectPtr<ComponentType>>>(InActor);
	}
};

TEST_CASE_METHOD(FPCGComponentPartitionTest, "PCG::ComponentPartition::PartitionPolicy", "[PCG][ComponentPartition][Policy]")
{
	SECTION("Lite follows the hierarchical generation of its graph")
	{
		FActorHarness Harness;
		UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>();
		CHECK(Lite->CanPartition());
		CHECK_FALSE(Lite->IsPartitioned());

		Lite->SetGraphInterface(MakeGraph(/*bHierarchical=*/false));
		CHECK_FALSE(Lite->IsPartitioned());
		CHECK_FALSE(Lite->GetExecutionState().IsPartitioned());

		Lite->SetGraphInterface(MakeGraph(/*bHierarchical=*/true));
		CHECK(Lite->IsPartitioned());
		CHECK(Lite->GetExecutionState().IsPartitioned());
	}

	SECTION("A component hosted by a partition actor is never partitioned")
	{
		APCGPartitionActor* PartitionActor = NewObject<APCGPartitionActor>();
		UPCGComponentLite* Lite = NewObject<UPCGComponentLite>(PartitionActor);
		PartitionActor->AddOwnedComponent(Lite);
		Lite->SetGraphInterface(MakeGraph(/*bHierarchical=*/true));

		CHECK_FALSE(Lite->CanPartition());
		CHECK_FALSE(Lite->IsPartitioned());
	}

	SECTION("Legacy follows its own flag")
	{
		FActorHarness Harness;
		UPCGComponent* Legacy = Harness.AddComponent<UPCGComponent>();
		Legacy->SetGraphInterface(MakeGraph(/*bHierarchical=*/true));
		CHECK_FALSE(Legacy->IsPartitioned());

		Legacy->bIsComponentPartitioned = true;
		CHECK(Legacy->IsPartitioned());
		CHECK(Legacy->GetExecutionState().IsPartitioned());
	}
}

TEST_CASE_METHOD(FPCGComponentPartitionTest, "PCG::ComponentPartition::OriginalOfNonLocal", "[PCG][ComponentPartition][Queries]")
{
	FActorHarness Harness;
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>();
	const IPCGGraphExecutionState& State = Lite->GetExecutionState();

	CHECK_FALSE(Lite->IsLocalComponent());
	CHECK(Lite->GetOriginalComponentBase() == Lite);
	CHECK(State.GetOriginalSource() == Lite);
	CHECK_FALSE(State.IsLocalSource());
	CHECK(State.GetGenerationGridSize() == PCGHiGenGrid::UninitializedGridSize());
	CHECK(Lite->GetGenerationGridSize() == PCGHiGenGrid::UnboundedGridSize());
	CHECK(State.GetGenerationGridCoords() == FIntVector::ZeroValue);
	CHECK(State.GetOriginalBounds() == State.GetBounds());
	CHECK(State.GetOriginalLocalSpaceBounds() == State.GetLocalSpaceBounds());
	CHECK(State.GetOriginalTransform().Equals(State.GetTransform()));

	UPCGComponent* Legacy = Harness.AddComponent<UPCGComponent>();
	CHECK(Legacy->GetOriginalComponentBase() == Legacy);
	CHECK(Legacy->GetExecutionState().GetOriginalSource() == Legacy);
}

TEST_CASE_METHOD(FPCGComponentPartitionTest, "PCG::ComponentPartition::GridDescriptor", "[PCG][ComponentPartition][Queries]")
{
	FActorHarness Harness;
	UPCGGraph* Graph = MakeGraph(/*bHierarchical=*/true);

	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>();
	Lite->SetGraphInterface(Graph);
	const FPCGGridDescriptor LiteDescriptor = Lite->GetGridDescriptor(GridSize);
	CHECK(LiteDescriptor.GetGridSize() == GridSize);
	CHECK(LiteDescriptor.Is2DGrid() == Graph->Use2DGrid());
	CHECK_FALSE(LiteDescriptor.IsRuntime());
	CHECK(Lite->GetExecutionState().GetGridDescriptor(GridSize) == LiteDescriptor);
	CHECK(Lite->Use2DGrid() == Graph->Use2DGrid());
	CHECK(Lite->GetExecutionState().Use2DGrid() == Graph->Use2DGrid());

	UPCGComponent* Legacy = Harness.AddComponent<UPCGComponent>();
	Legacy->SetGraphInterface(Graph);
	CHECK(Legacy->GetGridDescriptor(GridSize) == LiteDescriptor);
}

TEST_CASE_METHOD(FPCGComponentPartitionTest, "PCG::ComponentPartition::SynchronizeFromOriginal", "[PCG][ComponentPartition][Synchronization]")
{
	FActorHarness OriginalHarness;
	FActorHarness LocalHarness;
	UPCGGraph* Graph = MakeGraph(/*bHierarchical=*/true);

	SECTION("Shared state")
	{
		UPCGComponentLite* Original = OriginalHarness.AddComponent<UPCGComponentLite>();
		Original->SetGraphInterface(Graph);
		Original->Seed = 7;
		Original->ComponentTags.Add(TEXT("Tagged"));

		UPCGComponentLite* Local = LocalHarness.AddComponent<UPCGComponentLite>();
		Local->MarkAsLocalComponent();
		Local->SynchronizeFromOriginal(Original);

		CHECK(Local->Seed == 7);
		CHECK(Local->ComponentTags == Original->ComponentTags);
		CHECK(Local->GetGraph() == Graph);
		CHECK(Local->GetGraphInstance()->IsEquivalent(Original->GetGraphInstance()));
		CHECK(Local->IsLocalComponent());
	}

	SECTION("Legacy state")
	{
		UPCGComponent* Original = OriginalHarness.AddComponent<UPCGComponent>();
		Original->SetGraphInterface(Graph);
		Original->Seed = 11;
		Original->InputType = EPCGComponentInput::Landscape;
		Original->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;
		Original->bActivated = false;

		UPCGComponent* Local = LocalHarness.AddComponent<UPCGComponent>();
		Local->MarkAsLocalComponent();
		Local->SynchronizeFromOriginal(Original);

		CHECK(Local->Seed == 11);
		CHECK(Local->GetGraph() == Graph);
		CHECK(Local->InputType == EPCGComponentInput::Landscape);
		CHECK(Local->GenerationTrigger == EPCGComponentGenerationTrigger::GenerateOnDemand);
		CHECK_FALSE(Local->bActivated);
	}
}

TEST_CASE_METHOD(FPCGComponentPartitionTest, "PCG::ComponentPartition::PerPinOutput", "[PCG][ComponentPartition][PerPinOutput]")
{
	FActorHarness Harness;
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>();
	const IPCGGraphExecutionState& State = Lite->GetExecutionState();
	const FString Key = TEXT("Linkage");

	CHECK(State.RetrieveOutputDataForPin(Key) == nullptr);

	const FPCGDataCollection First = MakeCollection(1);
	State.StoreOutputDataForPin(Key, First);
	const FPCGDataCollection* Stored = State.RetrieveOutputDataForPin(Key);
	REQUIRE(Stored != nullptr);
	REQUIRE(Stored->TaggedData.Num() == 1);
	CHECK(Stored->TaggedData[0].Data == First.TaggedData[0].Data);
	CHECK(First.TaggedData[0].Data->HasUsage(EPCGDataUsage::ComponentPerPinOutputData));
	CHECK(State.RetrieveOutputDataForPin(TEXT("Other")) == nullptr);

	// Storing again under the same key replaces the previous data.
	const FPCGDataCollection Second = MakeCollection(2);
	State.StoreOutputDataForPin(Key, Second);
	Stored = State.RetrieveOutputDataForPin(Key);
	REQUIRE(Stored != nullptr);
	REQUIRE(Stored->TaggedData.Num() == 2);
	CHECK(Stored->TaggedData[0].Data == Second.TaggedData[0].Data);
	CHECK_FALSE(First.TaggedData[0].Data->HasUsage(EPCGDataUsage::ComponentPerPinOutputData));
	CHECK(Second.TaggedData[0].Data->HasUsage(EPCGDataUsage::ComponentPerPinOutputData));
	CHECK(Second.TaggedData[1].Data->HasUsage(EPCGDataUsage::ComponentPerPinOutputData));

	FPCGDataCollection Retained;
	Retained.TaggedData.Add(Second.TaggedData[0]);
	State.StoreOutputDataForPin(Key, Retained);
	CHECK(Second.TaggedData[0].Data->HasUsage(EPCGDataUsage::ComponentPerPinOutputData));
	CHECK_FALSE(Second.TaggedData[1].Data->HasUsage(EPCGDataUsage::ComponentPerPinOutputData));

	Lite->ClearPerPinGeneratedOutput();
	CHECK(State.RetrieveOutputDataForPin(Key) == nullptr);
	CHECK_FALSE(Second.TaggedData[0].Data->HasUsage(EPCGDataUsage::ComponentPerPinOutputData));
}

#if WITH_EDITOR
TEST_CASE_METHOD(FPCGComponentPartitionTest, "PCG::ComponentPartition::MigrateLegacyRecords", "[PCG][ComponentPartition][Serialization]")
{
	FActorHarness Originals;
	UPCGComponent* Original = Originals.AddComponent<UPCGComponent>();
	UPCGComponentLite* LiteOriginal = Originals.AddComponent<UPCGComponentLite>();
	APCGPartitionActor* PartitionActor = NewObject<APCGPartitionActor>();
	UPCGComponent* Local = NewObject<UPCGComponent>(PartitionActor);
	UPCGComponent* UnloadedOriginalLocal = NewObject<UPCGComponent>(PartitionActor);
	UPCGComponentLite* LiteLocal = NewObject<UPCGComponentLite>(PartitionActor);
	const FSoftObjectPath UnloadedOriginalPath(TEXT("/Game/PCGTests/UnloadedOriginal.UnloadedOriginal:PersistentLevel.Actor.PCGComponent"));
	TMap<TObjectPtr<UPCGComponent>, TSoftObjectPtr<UPCGComponent>>& LegacyRecords = GetRecords<UPCGComponent>(PartitionActor, "LocalToOriginal");
	TMap<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>& Records = GetRecords<UPCGComponentBase>(PartitionActor, "LocalToOriginalBase");
	LegacyRecords.Emplace(Local, Original);
	LegacyRecords.Emplace(UnloadedOriginalLocal, TSoftObjectPtr<UPCGComponent>(UnloadedOriginalPath));
	LegacyRecords.Emplace(nullptr, Original);
	Records.Emplace(LiteLocal, LiteOriginal);

	// Emit the old reflected property name and type, even though normal saves now skip deprecated properties.
	FMapProperty* LegacyProperty = FindFProperty<FMapProperty>(APCGPartitionActor::StaticClass(), "LocalToOriginal");
	REQUIRE(LegacyProperty != nullptr);
	REQUIRE(LegacyProperty->HasAnyPropertyFlags(CPF_Deprecated));
	TArray<uint8> Bytes;
	FObjectWriter Writer(Bytes);
	Writer.SetIsPersistent(true);
	Writer.SetPortFlags(PPF_UseDeprecatedProperties | PPF_ForceTaggedSerialization);
	PartitionActor->Serialize(Writer);
	REQUIRE_FALSE(Writer.IsError());
	LegacyRecords.Empty();
	Records.Empty();

	FObjectReader Reader(Bytes);
	Reader.SetIsPersistent(true);
	Reader.SetPortFlags(PPF_ForceTaggedSerialization);
	PartitionActor->Serialize(Reader);
	REQUIRE_FALSE(Reader.IsError());
	REQUIRE(LegacyRecords.Num() == 3);
	REQUIRE(Records.Num() == 1);
	CHECK_FALSE(Local->IsLocalComponent());
	CHECK_FALSE(LiteLocal->IsLocalComponent());

	SECTION("Loaded and unloaded originals migrate alongside Lite records")
	{
	}
	SECTION("An existing base record takes precedence")
	{
		Original = Originals.AddComponent<UPCGComponent>();
		Records.Emplace(Local, Original);
	}

	PartitionActor->SetFlags(RF_NeedPostLoad);
	Local->SetFlags(RF_NeedPostLoad);
	UnloadedOriginalLocal->SetFlags(RF_NeedPostLoad);
	LiteLocal->SetFlags(RF_NeedPostLoad);
	PartitionActor->ConditionalPostLoad();

	CHECK(LegacyRecords.IsEmpty());
	REQUIRE(Records.Num() == 3);
	CHECK_FALSE(Records.Contains(nullptr));
	CHECK(Records.FindChecked(UnloadedOriginalLocal).ToSoftObjectPath() == UnloadedOriginalPath);
	CHECK(Records.FindChecked(UnloadedOriginalLocal).IsPending());
	CHECK(PartitionActor->GetOriginalComponentBase(Local) == Original);
	CHECK(PartitionActor->GetOriginalComponentBase(LiteLocal) == LiteOriginal);
	CHECK(PartitionActor->GetLocalComponentBase(Original) == Local);
	CHECK(PartitionActor->GetLocalComponentBase(LiteOriginal) == LiteLocal);
	CHECK(Local->IsLocalComponent());
	CHECK(UnloadedOriginalLocal->IsLocalComponent());
	CHECK(LiteLocal->IsLocalComponent());
	CHECK(Local->GetGenerationGridSize() == PartitionActor->GetPCGGridSize());
	CHECK_FALSE(Local->HasAnyFlags(RF_NeedPostLoad));
	CHECK_FALSE(UnloadedOriginalLocal->HasAnyFlags(RF_NeedPostLoad));
	CHECK_FALSE(LiteLocal->HasAnyFlags(RF_NeedPostLoad));

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	CHECK(PartitionActor->GetAllLocalPCGComponents().Num() == 2);
	CHECK(PartitionActor->GetLocalComponent(Original) == Local);
	CHECK(PartitionActor->GetOriginalComponent(Local) == Original);
	CHECK(PartitionActor->GetAllOriginalPCGComponents().Num() == 1);
	CHECK(PartitionActor->GetAllOriginalPCGComponents().Contains(Original));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	TArray<uint8> ResavedBytes;
	// Even a populated deprecated map must not be written by a normal save.
	LegacyRecords.Emplace(Local, Original);
	FObjectWriter ResaveWriter(ResavedBytes);
	ResaveWriter.SetIsPersistent(true);
	ResaveWriter.SetPortFlags(PPF_ForceTaggedSerialization);
	PartitionActor->Serialize(ResaveWriter);
	REQUIRE_FALSE(ResaveWriter.IsError());
	LegacyRecords.Empty();
	APCGPartitionActor* ReloadedActor = NewObject<APCGPartitionActor>();
	FObjectReader ResaveReader(ResavedBytes);
	ResaveReader.SetIsPersistent(true);
	ResaveReader.SetPortFlags(PPF_ForceTaggedSerialization);
	ReloadedActor->Serialize(ResaveReader);
	REQUIRE_FALSE(ResaveReader.IsError());
	CHECK(GetRecords<UPCGComponent>(ReloadedActor, "LocalToOriginal").IsEmpty());
	const TMap<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>& ReloadedRecords = GetRecords<UPCGComponentBase>(ReloadedActor, "LocalToOriginalBase");
	REQUIRE(ReloadedRecords.Num() == 3);
	CHECK(ReloadedRecords.FindChecked(Local).Get() == Original);
	CHECK(ReloadedRecords.FindChecked(LiteLocal).Get() == LiteOriginal);
	CHECK(ReloadedRecords.FindChecked(UnloadedOriginalLocal).ToSoftObjectPath() == UnloadedOriginalPath);
}

#endif // WITH_EDITOR

TEST_CASE_METHOD(FPCGComponentPartitionTest, "PCG::ComponentPartition::UnifiedRecordRemapping", "[PCG][ComponentPartition][Serialization]")
{
	FActorHarness Originals;
	UPCGComponent* Original = Originals.AddComponent<UPCGComponent>();
	UPCGComponentLite* LiteOriginal = Originals.AddComponent<UPCGComponentLite>();
	APCGPartitionActor* PartitionActor = NewObject<APCGPartitionActor>();
	UPCGComponent* Local = NewObject<UPCGComponent>(PartitionActor);
	UPCGComponentLite* LiteLocal = NewObject<UPCGComponentLite>(PartitionActor);
	TMap<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>& Records = GetRecords<UPCGComponentBase>(PartitionActor, "LocalToOriginalBase");
	Records.Emplace(Local, Original);
	Records.Emplace(LiteLocal, LiteOriginal);
	UPCGComponent* ReplacementLocal = NewObject<UPCGComponent>(PartitionActor);
	PartitionActor->RemapLocalComponent(Local, ReplacementLocal);
	CHECK_FALSE(Records.Contains(Local));
	CHECK(PartitionActor->GetLocalComponentBase(Original) == ReplacementLocal);
	CHECK(PartitionActor->GetOriginalComponentBase(ReplacementLocal) == Original);
	CHECK(PartitionActor->GetLocalComponentBase(LiteOriginal) == LiteLocal);
	PartitionActor->RemoveLocalComponent(ReplacementLocal);
	CHECK(PartitionActor->GetLocalComponentBase(Original) == nullptr);
	CHECK(PartitionActor->HasGraphInstances());
	PartitionActor->RemoveLocalComponent(LiteLocal);
	CHECK_FALSE(PartitionActor->HasGraphInstances());
	CHECK_FALSE(PartitionActor->HasLocalPCGComponents());
#if WITH_EDITORONLY_DATA
	CHECK(GetRecords<UPCGComponent>(PartitionActor, "LocalToOriginal").IsEmpty());
#endif // WITH_EDITORONLY_DATA
}
