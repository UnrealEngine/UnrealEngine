// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Components/ComponentInterfaces.h"
#include "Engine/StaticMesh.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "HAL/PlatformProcess.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/Executor.h"
#include "Mass/ProcessingContext.h"
#include "Mass/TestableEnsures.h"
#include "MassCommonFragments.h"
#include "MassEngineTypes.h"
#include "MassEndOfFrameSubsystem.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassPrimitiveRenderStateHelper.h"
#include "MeshEntityComponent.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeExit.h"
#include "ObjectCacheContext.h"
#include "ObjectCacheEventSink.h"
#include "RenderingThread.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "SceneTypes.h"
#include "Templates/UnrealTemplate.h"
#include "Tests/AutomationCommon.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass"

// The CustomPrimitiveData scenarios cover the bridge from the mesh_component store to FMassCustomPrimitiveDataFragment on a live entity, and the ISM opt-out a non-empty store drives.
// The ISMBatching scenarios cover the material usage-flag opt-out the auto-ISM batching processor applies, its rollback CVar,
// and the re-key of a batched instance whose visual properties or determinant sign no longer match the group it was batched into.
// The Visibility scenario covers a visibility flip after entity creation: an invisible mesh leaves ISM batching and a visible one re-enters it.
// The Collision scenario covers the mesh's Collidable flag reaching the visualization fragment, which the collision view modes read through the proxy.
// The MaterialSnapshot scenarios cover the material override snapshot's contract with verse::material wrappers.
// The MaterialOverride scenario covers a SetMaterial override on a slot without a Verse field across a scene re-add.
namespace SceneGraphMassTests::Rendering
{

using SceneGraphTestFixtures::FScopedBoolCVar;
using SceneGraphTestFixtures::FSceneGraphMassTestFixture;
using SceneGraphTestFixtures::WorldTestFlags;

//-----------------------------------------------------------------------------
// The custom primitive data store lives on mesh_component and reaches the entity as FMassCustomPrimitiveDataFragment
// when the mesh enters the world, like the proxy impl that reads the store at every proxy creation.
// A flush then pushes the store to the live entity, and a re-flush overwrites the delivered value,
// which is what the per-player flow does on every invalidation.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassCustomPrimitiveDataFlushTest, TEST_NAME_ROOT ".CustomPrimitiveData.FlushDeliversFragment", WorldTestFlags)
bool FSceneGraphMassCustomPrimitiveDataFlushTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	// The implementation factory is picked when the component initializes, so both overrides must be in place before the mesh child is created.
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableCustomPrimitiveData{UE::SceneGraphConfig::MassCustomPrimitiveDataEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	FCustomPrimitiveData* Store = MeshComponent->GetCustomPrimitiveDataForWrite();
	UTEST_NOT_NULL(TEXT("The mesh component exposes a custom primitive data store"), Store);
	const TArray<float> AuthoredData = {0.25f, 0.5f, 0.75f, 1.0f};
	Store->Data = AuthoredData;

	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const FMassEntityView StagedView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is built"), StagedView.IsValid());
	UTEST_NOT_NULL(TEXT("Entering the world delivers the staged data"), StagedView.GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>());

	MeshComponent->FlushCustomPrimitiveDataToScene();

	const FMassEntityView FlushedView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The flushed entity is still valid"), FlushedView.IsValid());
	const FMassCustomPrimitiveDataFragment* Fragment = FlushedView.GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>();
	UTEST_NOT_NULL(TEXT("The flush delivers the custom primitive data fragment"), Fragment);
	UTEST_EQUAL(TEXT("The delivered fragment carries every authored slot"), Fragment->Data.Data.Num(), AuthoredData.Num());
	for (int32 SlotIndex = 0; SlotIndex < AuthoredData.Num() && SlotIndex < Fragment->Data.Data.Num(); ++SlotIndex)
	{
		UTEST_EQUAL(FString::Printf(TEXT("The delivered fragment carries the authored value in slot %d"), SlotIndex), Fragment->Data.Data[SlotIndex], AuthoredData[SlotIndex]);
	}

	constexpr float ReflushedValue = 0.125f;
	Store->Data[0] = ReflushedValue;
	MeshComponent->FlushCustomPrimitiveDataToScene();

	const FMassCustomPrimitiveDataFragment* ReflushedFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>();
	UTEST_NOT_NULL(TEXT("The re-flushed fragment is still present"), ReflushedFragment);
	UTEST_EQUAL(TEXT("The re-flushed fragment keeps every slot"), ReflushedFragment->Data.Data.Num(), AuthoredData.Num());
	UTEST_EQUAL(TEXT("The re-flush overwrites the delivered value"), ReflushedFragment->Data.Data[0], ReflushedValue);
	return true;
}

//-----------------------------------------------------------------------------
// An ISM group shares one primitive, so it cannot carry per-entity custom primitive data: a mesh whose store is
// non-empty when it enters the scene must not become an ISM candidate, while its plain sibling still does.
// The decision reads the store, not the component type, so staging the data directly stands in for the sibling
// component that reserves the slots in the runtime flow.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassCustomPrimitiveDataIsmOptOutTest, TEST_NAME_ROOT ".CustomPrimitiveData.StagedStoreOptsOutOfISM", WorldTestFlags)
bool FSceneGraphMassCustomPrimitiveDataIsmOptOutTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableCustomPrimitiveData{UE::SceneGraphConfig::MassCustomPrimitiveDataEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* PlainChild = nullptr;
	verse::mesh_component* PlainMesh = Fixture.CreateDetachedMeshChild(*this, PlainChild);
	verse::entity* CustomDataChild = nullptr;
	verse::mesh_component* CustomDataMesh = Fixture.CreateDetachedMeshChild(*this, CustomDataChild);
	if (!PlainMesh || !CustomDataMesh)
	{
		return false;
	}

	// Zeroed slots, as the reserving component stages them: the opt-out is driven by the store being non-empty, not by its values.
	FCustomPrimitiveData* Store = CustomDataMesh->GetCustomPrimitiveDataForWrite();
	UTEST_NOT_NULL(TEXT("The mesh component exposes a custom primitive data store"), Store);
	Store->Data.SetNumZeroed(4);

	UTEST_TRUE(TEXT("Adding both mesh children outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ PlainChild, CustomDataChild }));

	const FMassEntityView PlainView = UE::SceneGraphAPI::Mass::GetEntityView(PlainChild);
	UTEST_TRUE(TEXT("The plain mesh child's Mass entity is built"), PlainView.IsValid());
	UTEST_TRUE(TEXT("A mesh with an empty store stays an ISM candidate"), PlainView.HasTag<FMassRenderISMCandidateTag>());

	const FMassEntityView CustomDataView = UE::SceneGraphAPI::Mass::GetEntityView(CustomDataChild);
	UTEST_TRUE(TEXT("The custom data mesh child's Mass entity is built"), CustomDataView.IsValid());
	UTEST_FALSE(TEXT("A mesh staging custom primitive data opts out of ISM batching"), CustomDataView.HasTag<FMassRenderISMCandidateTag>());
	return true;
}

//-----------------------------------------------------------------------------
// The kill switch takes out both halves of the bridge: nothing is delivered on the flush, and with no delivery
// possible the mesh keeps its ISM batching.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassCustomPrimitiveDataKillSwitchTest, TEST_NAME_ROOT ".CustomPrimitiveData.KillSwitchSkipsDelivery", WorldTestFlags)
bool FSceneGraphMassCustomPrimitiveDataKillSwitchTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	const FScopedBoolCVar DisableCustomPrimitiveData{UE::SceneGraphConfig::MassCustomPrimitiveDataEnabledCVarName, false};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	FCustomPrimitiveData* Store = MeshComponent->GetCustomPrimitiveDataForWrite();
	UTEST_NOT_NULL(TEXT("The mesh component exposes a custom primitive data store"), Store);
	Store->Data = {0.25f, 0.5f, 0.75f, 1.0f};

	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	MeshComponent->FlushCustomPrimitiveDataToScene();

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is built"), View.IsValid());
	UTEST_NULL(TEXT("The kill switch suppresses the fragment delivery"), View.GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>());
	UTEST_TRUE(TEXT("The kill switch keeps the mesh in ISM batching"), View.HasTag<FMassRenderISMCandidateTag>());
	return true;
}

//-----------------------------------------------------------------------------
// The auto-ISM batching processor sends meshes whose materials lack the InstancedStaticMeshes usage flag back to
// the per-mesh path: through an instanced proxy such materials draw the default material in game sessions.
//-----------------------------------------------------------------------------

/** Transient material with the ISM usage flag set or cleared, wrapped for a mesh_component slot write; the material stays reachable as the wrapper's outer. */
static verse::material* CreateWrappedSlotMaterial(const bool bUsableWithInstancedStaticMeshes, const bool bTwoSided = false)
{
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, bUsableWithInstancedStaticMeshes);
	Material->TwoSided = bTwoSided;

	verse::material* Wrapper = NewObject<verse::material>(Material, NAME_None, RF_Transient);
	Wrapper->SetAssetPath(Material->GetPathName());
	return Wrapper;
}

static const TCHAR* BatchingProcessorClassPath = TEXT("/Script/MassEngine.MassInstantiateStaticMeshAndCreateISMRenderStateProcessor");
static const TCHAR* SetupProcessorClassPath = TEXT("/Script/MassEngine.MassSetupRenderStateProcessor");
static const TCHAR* DirtyInstanceProcessorClassPath = TEXT("/Script/MassEngine.MassDirtyRenderISMInstanceProcessor");
static const TCHAR* CreateProcessorClassPath = TEXT("/Script/MassEngine.MassCreateRenderStateProcessor");

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassISMMaterialUsageOptOutTest, TEST_NAME_ROOT ".ISMBatching.MaterialWithoutUsageFlagOptsOut", WorldTestFlags)
bool FSceneGraphMassISMMaterialUsageOptOutTest::RunTest(const FString& Parameters)
{
	// The exercised opt-out branch warns once per material, and the transient material is fresh every run.
	AddExpectedMessagePlain(TEXT("is missing the InstancedStaticMeshes usage flag"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	// Pin the requirement the scenario depends on: an ambient rollback value would invert every expectation below.
	const FScopedBoolCVar EnableUsageFlagRequirement{TEXT("mass.rendering.ISMRequireMaterialUsageFlags"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* UnflaggedChild = nullptr;
	verse::mesh_component* UnflaggedMesh = Fixture.CreateDetachedMeshChild(*this, UnflaggedChild);
	verse::entity* FlaggedChild = nullptr;
	verse::mesh_component* FlaggedMesh = Fixture.CreateDetachedMeshChild(*this, FlaggedChild);
	if (!UnflaggedMesh || !FlaggedMesh)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding both mesh children outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ UnflaggedChild, FlaggedChild }));

	// Written after the scene add: the override fragment swaps on the live entity before the batching
	// processor first runs, which the test drives explicitly below.
	UnflaggedMesh->SetMaterial(CreateWrappedSlotMaterial(false), 0);
	FlaggedMesh->SetMaterial(CreateWrappedSlotMaterial(true), 0);

	UTEST_TRUE(TEXT("The unflagged mesh enters the scene as an ISM candidate"), UE::SceneGraphAPI::Mass::GetEntityView(UnflaggedChild).HasTag<FMassRenderISMCandidateTag>());
	UTEST_TRUE(TEXT("The flagged mesh enters the scene as an ISM candidate"), UE::SceneGraphAPI::Mass::GetEntityView(FlaggedChild).HasTag<FMassRenderISMCandidateTag>());

	UMassProcessor* BatchingProcessor = CreateProcessorByPath(*this, Fixture, BatchingProcessorClassPath);
	UMassProcessor* PerMeshSetupProcessor = CreateProcessorByPath(*this, Fixture, SetupProcessorClassPath);
	if (!BatchingProcessor || !PerMeshSetupProcessor)
	{
		return false;
	}

	// One batching pass decides both fates; the per-mesh setup pass then picks up whatever lost its candidacy,
	// mirroring the SetupRenderState group order in the world pipeline.
	RunProcessor(Fixture, BatchingProcessor);
	RunProcessor(Fixture, PerMeshSetupProcessor);

	const FMassEntityView UnflaggedView = UE::SceneGraphAPI::Mass::GetEntityView(UnflaggedChild);
	UTEST_TRUE(TEXT("The unflagged mesh child's Mass entity is still valid"), UnflaggedView.IsValid());
	UTEST_FALSE(TEXT("A mesh whose material lacks the usage flag loses its ISM candidacy"), UnflaggedView.HasTag<FMassRenderISMCandidateTag>());
	UTEST_NOT_NULL(TEXT("The opted-out mesh lands on the per-mesh render path"), UnflaggedView.GetFragmentDataPtr<FMassRenderStaticMeshFragment>());
	UTEST_NULL(TEXT("The opted-out mesh is not linked into an ISM group"), UnflaggedView.GetFragmentDataPtr<FMassRenderISMInstanceFragment>());

	const FMassEntityView FlaggedView = UE::SceneGraphAPI::Mass::GetEntityView(FlaggedChild);
	UTEST_TRUE(TEXT("The flagged mesh child's Mass entity is still valid"), FlaggedView.IsValid());
	UTEST_NOT_NULL(TEXT("The flagged mesh links into an ISM group"), FlaggedView.GetFragmentDataPtr<FMassRenderISMInstanceFragment>());
	UTEST_NULL(TEXT("The batched mesh does not take the per-mesh path"), FlaggedView.GetFragmentDataPtr<FMassRenderStaticMeshFragment>());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassISMMaterialUsageKillSwitchTest, TEST_NAME_ROOT ".ISMBatching.UsageFlagKillSwitchKeepsBatching", WorldTestFlags)
bool FSceneGraphMassISMMaterialUsageKillSwitchTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	const FScopedBoolCVar DisableUsageFlagRequirement{TEXT("mass.rendering.ISMRequireMaterialUsageFlags"), false};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	MeshComponent->SetMaterial(CreateWrappedSlotMaterial(false), 0);

	UMassProcessor* BatchingProcessor = CreateProcessorByPath(*this, Fixture, BatchingProcessorClassPath);
	if (!BatchingProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, BatchingProcessor);

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is still valid"), View.IsValid());
	UTEST_TRUE(TEXT("With the requirement disabled the unflagged mesh keeps its candidacy"), View.HasTag<FMassRenderISMCandidateTag>());
	UTEST_NOT_NULL(TEXT("With the requirement disabled the unflagged mesh still batches"), View.GetFragmentDataPtr<FMassRenderISMInstanceFragment>());
	return true;
}

//-----------------------------------------------------------------------------
// A visual property change on a batched instance swaps the shared fragments its ISM group was keyed on;
// the dirty-instance processor must re-key the instance into a group matching the new values.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassISMVisualChangeRekeyTest, TEST_NAME_ROOT ".ISMBatching.VisualChangeRekeysBatchedInstance", WorldTestFlags)
bool FSceneGraphMassISMVisualChangeRekeyTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableUsageFlagRequirement{TEXT("mass.rendering.ISMRequireMaterialUsageFlags"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	MeshComponent->SetMaterial(CreateWrappedSlotMaterial(true), 0);

	// The dirty processor subscribes to its signals during initialization, so it must exist before the visual
	// change below raises them; outered to the test world so its initialization can reach the signal subsystem.
	UClass* DirtyProcessorClass = FindObject<UClass>(nullptr, DirtyInstanceProcessorClassPath);
	UTEST_NOT_NULL(TEXT("The dirty-instance processor class is found"), DirtyProcessorClass);
	UMassProcessor* DirtyProcessor = NewObject<UMassProcessor>(Fixture.WorldWrapper.GetTestWorld(), DirtyProcessorClass, NAME_None, RF_Transient);
	DirtyProcessor->CallInitialize(Fixture.WorldWrapper.GetTestWorld(), Fixture.EntityManager->AsShared());

	UMassProcessor* BatchingProcessor = CreateProcessorByPath(*this, Fixture, BatchingProcessorClassPath);
	if (!BatchingProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, BatchingProcessor);
	UTEST_NOT_NULL(TEXT("The mesh batches into an ISM group"), UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>());

	// Swaps the visualization shared fragment and raises MeshVisualPropertyChanged on the entity.
	MeshComponent->SetCastShadow(!MeshComponent->GetCastShadow());

	RunProcessor(Fixture, DirtyProcessor);
	const FMassEntityView RekeyedView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is still valid"), RekeyedView.IsValid());
	UTEST_NULL(TEXT("The visual change unlinks the instance from its stale group"), RekeyedView.GetFragmentDataPtr<FMassRenderISMInstanceFragment>());
	UTEST_TRUE(TEXT("The unlinked mesh keeps its ISM candidacy"), RekeyedView.HasTag<FMassRenderISMCandidateTag>());

	RunProcessor(Fixture, BatchingProcessor);
	UTEST_NOT_NULL(TEXT("The mesh re-batches into a group keyed on the new values"),
		UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>());
	return true;
}

//-----------------------------------------------------------------------------
// A determinant sign flip at runtime moves the instance between the normal and reverse-culled sibling groups. It raises
// only TransformChanged, so the dirty-instance processor's in-place fast path must detect the mismatch and re-key instead.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassISMDeterminantFlipRekeyTest, TEST_NAME_ROOT ".ISMBatching.DeterminantFlipRekeysBatchedInstance", WorldTestFlags)
bool FSceneGraphMassISMDeterminantFlipRekeyTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableUsageFlagRequirement{TEXT("mass.rendering.ISMRequireMaterialUsageFlags"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	MeshComponent->SetMaterial(CreateWrappedSlotMaterial(true), 0);

	UClass* DirtyProcessorClass = FindObject<UClass>(nullptr, DirtyInstanceProcessorClassPath);
	UTEST_NOT_NULL(TEXT("The dirty-instance processor class is found"), DirtyProcessorClass);
	UMassProcessor* DirtyProcessor = NewObject<UMassProcessor>(Fixture.WorldWrapper.GetTestWorld(), DirtyProcessorClass, NAME_None, RF_Transient);
	DirtyProcessor->CallInitialize(Fixture.WorldWrapper.GetTestWorld(), Fixture.EntityManager->AsShared());

	UMassProcessor* BatchingProcessor = CreateProcessorByPath(*this, Fixture, BatchingProcessorClassPath);
	if (!BatchingProcessor)
	{
		return false;
	}
	// Created with a positive-determinant transform, so it batches into the non-mirrored group.
	RunProcessor(Fixture, BatchingProcessor);
	UTEST_NOT_NULL(TEXT("The unmirrored mesh batches into an ISM group"), UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>());

	// Flip the instance transform to a negative determinant and raise only TransformChanged, exactly the pure-transform fast-path input.
	const FTransform MirroredTransform(FQuat::Identity, FVector::ZeroVector, FVector(-1.0, 1.0, 1.0));
	UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().SetTransform(MirroredTransform);
	UE::SceneGraphAPI::Mass::Signal(Child, UE::Mass::Signals::TransformChanged);

	RunProcessor(Fixture, DirtyProcessor);
	const FMassEntityView RekeyedView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is still valid"), RekeyedView.IsValid());
	UTEST_NULL(TEXT("The sign flip unlinks the instance from its unmirrored group"), RekeyedView.GetFragmentDataPtr<FMassRenderISMInstanceFragment>());
	UTEST_TRUE(TEXT("The unlinked mesh keeps its ISM candidacy"), RekeyedView.HasTag<FMassRenderISMCandidateTag>());

	RunProcessor(Fixture, BatchingProcessor);
	UTEST_NOT_NULL(TEXT("The mirrored mesh re-batches into the reverse-culled sibling group"),
		UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>());
	return true;
}

//-----------------------------------------------------------------------------
// A two-sided mesh never back-face culls, so it does not split by mirror and one group holds both signs. A determinant
// sign flip on such an instance must NOT re-key: a needless tear-down of the whole group proxy every frame it moves.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassISMTwoSidedFlipKeepsFastPathTest, TEST_NAME_ROOT ".ISMBatching.TwoSidedSignFlipKeepsInstanceInPlace", WorldTestFlags)
bool FSceneGraphMassISMTwoSidedFlipKeepsFastPathTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableUsageFlagRequirement{TEXT("mass.rendering.ISMRequireMaterialUsageFlags"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	MeshComponent->SetMaterial(CreateWrappedSlotMaterial(/*bUsableWithInstancedStaticMeshes*/true, /*bTwoSided*/true), 0);

	UClass* DirtyProcessorClass = FindObject<UClass>(nullptr, DirtyInstanceProcessorClassPath);
	UTEST_NOT_NULL(TEXT("The dirty-instance processor class is found"), DirtyProcessorClass);
	UMassProcessor* DirtyProcessor = NewObject<UMassProcessor>(Fixture.WorldWrapper.GetTestWorld(), DirtyProcessorClass, NAME_None, RF_Transient);
	DirtyProcessor->CallInitialize(Fixture.WorldWrapper.GetTestWorld(), Fixture.EntityManager->AsShared());

	UMassProcessor* BatchingProcessor = CreateProcessorByPath(*this, Fixture, BatchingProcessorClassPath);
	if (!BatchingProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, BatchingProcessor);
	const FMassRenderISMInstanceFragment* BatchedInstance = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>();
	UTEST_NOT_NULL(TEXT("The two-sided mesh batches into an ISM group"), BatchedInstance);
	const int32 InstanceIndexBeforeFlip = BatchedInstance->InstanceIndex;
	UTEST_TRUE(TEXT("The two-sided instance has a slot"), InstanceIndexBeforeFlip != INDEX_NONE);

	// The slot the instance is drawn from, so the test proves the fast path wrote the new pose rather than skipping the instance.
	const FMatrix* SlotBeforeFlip = FindInstanceSlotMatrix(Fixture, Child);
	UTEST_NOT_NULL(TEXT("The two-sided instance has a drawn slot before the flip"), SlotBeforeFlip);
	UTEST_TRUE(TEXT("The two-sided instance is drawn unmirrored before the flip"), SlotBeforeFlip->Determinant() > 0.0);

	// Flip to a negative determinant and raise only TransformChanged, as a moving mirrored instance does every frame.
	const FTransform MirroredTransform(FQuat::Identity, FVector::ZeroVector, FVector(-1.0, 1.0, 1.0));
	UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().SetTransform(MirroredTransform);
	UE::SceneGraphAPI::Mass::Signal(Child, UE::Mass::Signals::TransformChanged);

	RunProcessor(Fixture, DirtyProcessor);
	const FMassRenderISMInstanceFragment* AfterFlip = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>();
	UTEST_NOT_NULL(TEXT("The two-sided instance stays in its group across a sign flip"), AfterFlip);
	UTEST_EQUAL(TEXT("The two-sided instance keeps its slot rather than re-keying"), AfterFlip->InstanceIndex, InstanceIndexBeforeFlip);
	const FMatrix* SlotAfterFlip = FindInstanceSlotMatrix(Fixture, Child);
	UTEST_NOT_NULL(TEXT("The two-sided instance has a drawn slot after the flip"), SlotAfterFlip);
	UTEST_TRUE(TEXT("The two-sided instance slot is drawn with the mirrored pose"), SlotAfterFlip->Determinant() < 0.0);
	return true;
}

//-----------------------------------------------------------------------------
// Entity creation gates the visualization on IsVisible, but the value can flip afterwards (Verse property writes land after
// the creation snapshot on uncooked loads): a mesh turning invisible must leave ISM batching, one turning visible must re-enter it.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassVisibilityFlipTest, TEST_NAME_ROOT ".Visibility.FlipAfterCreationReconcilesBatching", WorldTestFlags)
bool FSceneGraphMassVisibilityFlipTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	UTEST_TRUE(TEXT("The visible mesh is an ISM candidate on creation"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassRenderISMCandidateTag>());

	UMassProcessor* BatchingProcessor = CreateProcessorByPath(*this, Fixture, BatchingProcessorClassPath);
	if (!BatchingProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, BatchingProcessor);
	UTEST_NOT_NULL(TEXT("The visible mesh batches into an ISM group"), UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>());

	MeshComponent->SetIsVisible(Eaccessor{}, false);

	// The observer's unlink is deferred; at runtime it flushes with the current processing phase, so the mesh re-batches a frame later.
	Fixture.EntityManager->FlushCommands();
	const FMassEntityView HiddenView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is still valid"), HiddenView.IsValid());
	UTEST_FALSE(TEXT("The invisible mesh drops its ISM candidacy"), HiddenView.HasTag<FMassRenderISMCandidateTag>());
	UTEST_NULL(TEXT("The invisible mesh is unlinked from its ISM group"), HiddenView.GetFragmentDataPtr<FMassRenderISMInstanceFragment>());

	MeshComponent->SetIsVisible(Eaccessor{}, true);
	UTEST_TRUE(TEXT("The mesh turning visible regains its ISM candidacy"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassRenderISMCandidateTag>());

	RunProcessor(Fixture, BatchingProcessor);
	const FMassRenderISMInstanceFragment* RebatchedInstance = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>();
	UTEST_NOT_NULL(TEXT("The mesh turning visible batches again"), RebatchedInstance);
	UTEST_NOT_EQUAL(TEXT("The re-batched mesh owns a live ISM instance"), RebatchedInstance->InstanceIndex, static_cast<int32>(INDEX_NONE));
	return true;
}

//-----------------------------------------------------------------------------
// The collision view modes hide a proxy without collision, so a collidable mesh must publish collision with its visualization
// and a mesh that is not collidable must not.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassCollidableTest, TEST_NAME_ROOT ".Collision.CollidableReachesVisualizationFragment", WorldTestFlags)
bool FSceneGraphMassCollidableTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* CollidableChild = nullptr;
	verse::mesh_component* CollidableMesh = Fixture.CreateDetachedMeshChild(*this, CollidableChild);
	verse::entity* NonCollidableChild = nullptr;
	verse::mesh_component* NonCollidableMesh = Fixture.CreateDetachedMeshChild(*this, NonCollidableChild);
	if (!CollidableMesh || !NonCollidableMesh)
	{
		return false;
	}
	NonCollidableMesh->SetCollidable(Eaccessor{}, false);

	UTEST_TRUE(TEXT("Adding the mesh children outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ CollidableChild, NonCollidableChild }));

	const FMassVisualizationMeshFragment* CollidableFragment = UE::SceneGraphAPI::Mass::GetEntityView(CollidableChild).GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>();
	UTEST_NOT_NULL(TEXT("The collidable mesh publishes its visualization"), CollidableFragment);
	UTEST_TRUE(TEXT("A collidable mesh publishes collision"), static_cast<bool>(CollidableFragment->CollisionEnabled));

	const FMassVisualizationMeshFragment* NonCollidableFragment = UE::SceneGraphAPI::Mass::GetEntityView(NonCollidableChild).GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>();
	UTEST_NOT_NULL(TEXT("The mesh that is not collidable publishes its visualization"), NonCollidableFragment);
	UTEST_FALSE(TEXT("A mesh that is not collidable publishes no collision"), static_cast<bool>(NonCollidableFragment->CollisionEnabled));
	return true;
}

//-----------------------------------------------------------------------------
// A resolved Mesh wrapper whose AssetPathName changes under the component's snapshot is reported (ensureAlways),
// not propagated: the mesh is baked into FMassStaticMeshFragment at initialization, like the material snapshot.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMeshPathChangeReportedTest, TEST_NAME_ROOT ".MeshSnapshot.PathChangeUnderSnapshotIsReported", WorldTestFlags)
bool FSceneGraphMassMeshPathChangeReportedTest::RunTest(const FString& Parameters)
{
	// The report logs one error per line (condition, message twice, "Handled ensure", the callstack, blank separators), so the log
	// side is only silenced and the positive check counts through the ensure delegate instead.
	AddExpectedErrorPlain(TEXT("hold a snapshot of the previous resolution"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Stack"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("\\[Callstack\\]"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("^$"), EAutomationExpectedErrorFlags::Contains, -1);

	int32 ReportedPathChanges = 0;
	const FDelegateHandle EnsureHandle = FCoreDelegates::OnEnsureFailed.AddLambda(
		[&ReportedPathChanges](const ANSICHAR*, const ANSICHAR*, int32, const TCHAR* Msg, const TCHAR*)
		{
			if (FCString::Strstr(Msg, TEXT("hold a snapshot of the previous resolution")))
			{
				++ReportedPathChanges;
			}
		});
	ON_SCOPE_EXIT
	{
		FCoreDelegates::OnEnsureFailed.Remove(EnsureHandle);
	};

	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	UStaticMesh* InitialStaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset());
	UTEST_NOT_NULL(TEXT("The mesh resolves to a static mesh at init"), InitialStaticMesh);

	const FMassStaticMeshFragment* InitialFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>();
	UTEST_NOT_NULL(TEXT("The mesh entity carries a static mesh fragment"), InitialFragment);
	UTEST_EQUAL(TEXT("The fragment snapshots the initial static mesh"), InitialFragment->Mesh.Get(), static_cast<const UStaticMesh*>(InitialStaticMesh));
	UTEST_EQUAL(TEXT("Nothing is reported while the path stands"), ReportedPathChanges, 0);

	// A second real asset rather than an empty path, so the changed path still resolves to a mesh.
	static const TCHAR* SecondMeshAssetPath = TEXT("/Engine/BasicShapes/Sphere.Sphere");
	verse::mesh* SameWrapper = MeshComponent->Mesh.Get().Get();
	UTEST_NOT_NULL(TEXT("The component's resolved mesh wrapper is reachable"), SameWrapper);
	{
#if !UE_BUILD_SHIPPING
		// The path change is meant to ensure; keep an attached debugger from breaking on it.
		const TGuardValue<bool> IgnoreDebugger(GIgnoreDebugger, true);
#endif
		SameWrapper->SetAssetPath(SecondMeshAssetPath);
	}
	UTEST_EQUAL(TEXT("The path change under the snapshot is reported exactly once"), ReportedPathChanges, 1);

	const FMassStaticMeshFragment* FragmentAfterReportedChange = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>();
	UTEST_NOT_NULL(TEXT("The mesh entity still carries a static mesh fragment"), FragmentAfterReportedChange);
	UTEST_EQUAL(TEXT("The snapshot is not refreshed by the reported path change"), FragmentAfterReportedChange->Mesh.Get(), static_cast<const UStaticMesh*>(InitialStaticMesh));
	return true;
}

//-----------------------------------------------------------------------------
// Coverage for the material override snapshot's contract with verse::material wrappers.
// The snapshot is taken once per materials change and never refreshed: a wrapper whose asset path is still unassigned
// snapshots as an unassigned slot (the override fragment is suppressed, as for untouched Verse field defaults), and a
// wrapper whose path changes underneath the snapshot reports the unsupported ordering instead of propagating it.
//-----------------------------------------------------------------------------

/** Prebuilt engine material the resolved wrappers point at; loaded up front so resolution never sync-loads mid-test. */
static const TCHAR* SnapshotMaterialAssetPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");

/**
 * A second prebuilt engine material, so a wrapper can be re-pointed under a snapshot.
 * It is the engine default material, so it needs no preload.
 */
static const TCHAR* SecondSnapshotMaterialAssetPath = TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial");


/** The shared game world plus a live cube mesh child, the subject of every snapshot scenario. */
struct FMaterialSnapshotTestFixture : public SceneGraphTestFixtures::FSceneGraphGameWorldFixture
{
	/**
	 * CreateDetachedMeshChild, then adds it to the scene so its Mass entity builds synchronously.
	 * Returns nullptr, after reporting, when the child could not be set up or built.
	 */
	verse::mesh_component* CreateLiveMeshChild(FAutomationTestBase& Test, verse::entity*& OutChild)
	{
		verse::mesh_component* MeshComponent = CreateDetachedMeshChild(Test, OutChild);
		if (!MeshComponent)
		{
			return nullptr;
		}
		if (!RootEntity->AddEntitiesNative({ OutChild }) || !UE::SceneGraphAPI::Mass::GetEntityView(OutChild).IsValid())
		{
			Test.AddError(TEXT("Failed to build the Mass entity on the synchronous path"));
			return nullptr;
		}
		return MeshComponent;
	}
};

/** Wrapper with no asset path assigned yet, standing in for a fresh digest instance whose lazy resolution has not run. */
static verse::material* CreateUnresolvedWrapper()
{
	return NewObject<verse::material>(GetTransientPackage(), NAME_None, RF_Transient);
}

// The snapshot never refreshes, so an unresolved wrapper must not leave a stale override behind: unresolved at snapshot
// time it is an unassigned slot, and the override fragment is suppressed like any untouched Verse field default.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMaterialUnresolvedSnapshotTest,
	TEST_NAME_ROOT ".MaterialSnapshot.UnresolvedWrapperContributesNoOverride", WorldTestFlags)
bool FSceneGraphMassMaterialUnresolvedSnapshotTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	FMaterialSnapshotTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateLiveMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	MeshComponent->SetMaterial(CreateUnresolvedWrapper(), 0);

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is still valid"), View.IsValid());
	UTEST_NULL(TEXT("An unresolved wrapper leaves no override fragment"), View.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>());
	return true;
}

// A wrapper's asset path is final once a consumer holds its snapshot: a later change is reported, and the snapshot
// deliberately stays as taken rather than following the new path.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMaterialPathChangeReportedTest,
	TEST_NAME_ROOT ".MaterialSnapshot.PathChangeUnderSnapshotIsReported", WorldTestFlags)
bool FSceneGraphMassMaterialPathChangeReportedTest::RunTest(const FString& Parameters)
{
	// UVerseAssetPtr::SetAssetPath reports the one path change below through an ensureAlways
	// (so a rerun in the same process reports it again).
	// The report logs one error per line - the condition, the message (twice), "=== Handled ensure: ===", "Stack:", the callstack and blank
	// separators - so the log side is only silenced, and the positive check goes through the ensure delegate instead.
	AddExpectedErrorPlain(TEXT("hold a snapshot of the previous resolution"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Stack"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("\\[Callstack\\]"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("^$"), EAutomationExpectedErrorFlags::Contains, -1);

	int32 ReportedPathChanges = 0;
	const FDelegateHandle EnsureHandle = FCoreDelegates::OnEnsureFailed.AddLambda(
		[&ReportedPathChanges](const ANSICHAR*, const ANSICHAR*, int32, const TCHAR* Msg, const TCHAR*)
		{
			if (FCString::Strstr(Msg, TEXT("hold a snapshot of the previous resolution")))
			{
				++ReportedPathChanges;
			}
		});
	ON_SCOPE_EXIT
	{
		FCoreDelegates::OnEnsureFailed.Remove(EnsureHandle);
	};

	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	FMaterialSnapshotTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	UMaterialInterface* SnapshottedMaterial = LoadObject<UMaterialInterface>(nullptr, SnapshotMaterialAssetPath);
	UTEST_NOT_NULL(TEXT("The engine material the wrapper points at loads"), SnapshottedMaterial);

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateLiveMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	verse::material* Wrapper = CreateUnresolvedWrapper();
	Wrapper->SetAssetPath(SnapshotMaterialAssetPath);
	MeshComponent->SetMaterial(Wrapper, 0);

	const FMassOverrideMaterialsFragment* Overrides = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>();
	UTEST_NOT_NULL(TEXT("The resolved wrapper snapshots into an override fragment"), Overrides);
	UTEST_EQUAL(TEXT("The override slot carries the snapshotted material"), Overrides->OverrideMaterials[0].Get(), SnapshottedMaterial);

	UTEST_EQUAL(TEXT("Nothing is reported while the path stands"), ReportedPathChanges, 0);

	// A second real material rather than unassigning, so the changed path still resolves to a material.
	{
#if !UE_BUILD_SHIPPING
		// The path change is meant to ensure; keep an attached debugger from breaking on it.
		const TGuardValue<bool> IgnoreDebugger(GIgnoreDebugger, true);
#endif
		Wrapper->SetAssetPath(SecondSnapshotMaterialAssetPath);
	}
	UTEST_EQUAL(TEXT("The path change under the snapshot is reported exactly once"), ReportedPathChanges, 1);

	Overrides = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>();
	UTEST_NOT_NULL(TEXT("The snapshot is not refreshed by the path change"), Overrides);
	UTEST_EQUAL(TEXT("The override slot still carries the snapshotted material"), Overrides->OverrideMaterials[0].Get(), SnapshottedMaterial);
	return true;
}

// A component removed from the scene holds no snapshot, so a path change on a wrapper it still caches is not reported.
// The editor hits this when a deleted prefab kept alive by the undo buffer has its material asset force-deleted.
// The re-add registers again, so a later path change is reported.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMaterialPathChangeOutOfSceneTest,
	TEST_NAME_ROOT ".MaterialSnapshot.PathChangeOutOfSceneIsNotReported", WorldTestFlags)
bool FSceneGraphMassMaterialPathChangeOutOfSceneTest::RunTest(const FString& Parameters)
{
	// The one path change after the re-add is reported.
	// The log side is silenced as in PathChangeUnderSnapshotIsReported.
	AddExpectedErrorPlain(TEXT("hold a snapshot of the previous resolution"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Stack"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("\\[Callstack\\]"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("^$"), EAutomationExpectedErrorFlags::Contains, -1);

	int32 ReportedPathChanges = 0;
	const FDelegateHandle EnsureHandle = FCoreDelegates::OnEnsureFailed.AddLambda(
		[&ReportedPathChanges](const ANSICHAR*, const ANSICHAR*, int32, const TCHAR* Msg, const TCHAR*)
		{
			if (FCString::Strstr(Msg, TEXT("hold a snapshot of the previous resolution")))
			{
				++ReportedPathChanges;
			}
		});
	ON_SCOPE_EXIT
	{
		FCoreDelegates::OnEnsureFailed.Remove(EnsureHandle);
	};

	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	FMaterialSnapshotTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	UTEST_NOT_NULL(TEXT("The engine material the wrapper points at loads"), LoadObject<UMaterialInterface>(nullptr, SnapshotMaterialAssetPath));

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateLiveMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	verse::material* Wrapper = CreateUnresolvedWrapper();
	Wrapper->SetAssetPath(SnapshotMaterialAssetPath);
	MeshComponent->SetMaterial(Wrapper, 0);
	UTEST_NOT_NULL(TEXT("The resolved wrapper snapshots into an override fragment")
		, UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>());

	UTEST_TRUE(TEXT("Removing the mesh child from the scene succeeds"), Fixture.RootEntity->RemoveEntitiesNative({ Child }));
	UTEST_EQUAL(TEXT("The removed component still caches the wrapper"), MeshComponent->GetMaterial(0), Wrapper);

	// Stands in for the editor force-delete: the path changes on a wrapper the removed component still caches.
	{
#if !UE_BUILD_SHIPPING
		// Should the path change ensure, keep an attached debugger from breaking on it.
		const TGuardValue<bool> IgnoreDebugger(GIgnoreDebugger, true);
#endif
		Wrapper->SetAssetPath(SecondSnapshotMaterialAssetPath);
	}
	UTEST_EQUAL(TEXT("A path change on a component out of the scene is not reported"), ReportedPathChanges, 0);

	UTEST_TRUE(TEXT("Adding the mesh child back to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	UTEST_TRUE(TEXT("The re-add rebuilds the Mass entity synchronously"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	UTEST_NULL(TEXT("The default-material wrapper leaves no override fragment after the re-add")
		, UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>());

	// The report below proves the registration.
	{
#if !UE_BUILD_SHIPPING
		// Keep an attached debugger from breaking on the intended ensure.
		const TGuardValue<bool> IgnoreDebugger(GIgnoreDebugger, true);
#endif
		Wrapper->SetAssetPath(SnapshotMaterialAssetPath);
	}
	UTEST_EQUAL(TEXT("A path change after the re-add is reported exactly once"), ReportedPathChanges, 1);
	return true;
}

// A native mesh_component carries no generated Verse slot fields, so a SetMaterial override lives only in the cached array.
// The material cache refresh on a scene re-add rebuilds that array from the fields and must keep the override in the slot no field backs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMaterialOverrideSurvivesReAddTest,
	TEST_NAME_ROOT ".MaterialOverride.SurvivesSceneReAdd", WorldTestFlags)
bool FSceneGraphMassMaterialOverrideSurvivesReAddTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FMaterialSnapshotTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	UMaterialInterface* OverrideMaterial = LoadObject<UMaterialInterface>(nullptr, SnapshotMaterialAssetPath);
	UTEST_NOT_NULL(TEXT("The engine material the wrapper points at loads"), OverrideMaterial);

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateLiveMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	verse::material* Wrapper = CreateUnresolvedWrapper();
	Wrapper->SetAssetPath(SnapshotMaterialAssetPath);
	MeshComponent->SetMaterial(Wrapper, 0);
	UTEST_EQUAL(TEXT("The override is in the slot before the re-add"), MeshComponent->GetMaterial(0), Wrapper);
	UTEST_NOT_NULL(TEXT("The live entity carries the override fragment before the re-add")
		, UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>());

	UTEST_TRUE(TEXT("Removing the mesh child from the scene succeeds"), Fixture.RootEntity->RemoveEntitiesNative({ Child }));
	UTEST_TRUE(TEXT("Adding the mesh child back to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	UTEST_EQUAL(TEXT("The override is still in the slot after the re-add"), MeshComponent->GetMaterial(0), Wrapper);

	const FMassEntityView RebuiltView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The re-add rebuilds the Mass entity synchronously"), RebuiltView.IsValid());
	UTEST_NOT_NULL(TEXT("The rebuilt entity carries the static mesh fragment"), RebuiltView.GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>());
	const FMassOverrideMaterialsFragment* Overrides = RebuiltView.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>();
	UTEST_NOT_NULL(TEXT("The rebuilt entity carries the override fragment"), Overrides);
	UTEST_EQUAL(TEXT("The override slot carries the override material"), Overrides->OverrideMaterials[0].Get(), OverrideMaterial);
	return true;
}

//-----------------------------------------------------------------------------
// Two meshes with equal render settings batch into two groups, one per mesh, and those groups share one chunk.
// The batching processor registers the group's shared values by value, so equal settings never open a chunk per group.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassISMGroupChunkSharingTest, TEST_NAME_ROOT ".ISMBatching.GroupsWithEqualSettingsShareAChunk", WorldTestFlags)
bool FSceneGraphMassISMGroupChunkSharingTest::RunTest(const FString& Parameters)
{
	using SceneGraphTestFixtures::BindStaticMesh;
	using SceneGraphTestFixtures::DoEntitiesShareAChunk;
	using SceneGraphTestFixtures::SphereMeshAssetPath;

	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* CubeChild = nullptr;
	verse::mesh_component* CubeMesh = Fixture.CreateDetachedMeshChild(*this, CubeChild);
	verse::entity* SphereChild = nullptr;
	verse::mesh_component* SphereMesh = Fixture.CreateDetachedChildWith<verse::mesh_component>(*this, SphereChild);
	if (!CubeMesh || !SphereMesh || !BindStaticMesh(*this, SphereMesh, SphereMeshAssetPath))
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding both mesh children outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ CubeChild, SphereChild }));
	// The same material on both keeps the usage flag requirement out of the picture and gives both groups equal override values.
	verse::material* Material = CreateWrappedSlotMaterial(true);
	CubeMesh->SetMaterial(Material, 0);
	SphereMesh->SetMaterial(Material, 0);

	UMassProcessor* BatchingProcessor = CreateProcessorByPath(*this, Fixture, BatchingProcessorClassPath);
	if (!BatchingProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, BatchingProcessor);

	const FMassRenderISMLinkFragment* CubeLink = UE::SceneGraphAPI::Mass::GetEntityView(CubeChild).GetConstSharedFragmentDataPtr<FMassRenderISMLinkFragment>();
	const FMassRenderISMLinkFragment* SphereLink = UE::SceneGraphAPI::Mass::GetEntityView(SphereChild).GetConstSharedFragmentDataPtr<FMassRenderISMLinkFragment>();
	UTEST_NOT_NULL(TEXT("The cube batches into an ISM group"), CubeLink);
	UTEST_NOT_NULL(TEXT("The sphere batches into an ISM group"), SphereLink);
	UTEST_TRUE(TEXT("Different meshes batch into different groups"), CubeLink->LinkedEntityHandle != SphereLink->LinkedEntityHandle);
	UTEST_TRUE(TEXT("The two groups share a chunk"), DoEntitiesShareAChunk(*Fixture.EntityManager, CubeLink->LinkedEntityHandle, SphereLink->LinkedEntityHandle));
	return true;
}

//-----------------------------------------------------------------------------
// An instance leaving its group, re-keyed by the dirty-instance processor or removed with its entity,
// releases the group's render state and returns the group to the create query.
// The group's mesh and materials did not change, so it is not invalidated: no RenderStateDirty rebuild is pending.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassISMInstanceChangeRecreatesGroupTest
	, TEST_NAME_ROOT ".ISMBatching.InstanceChangeRecreatesItsGroupWithoutInvalidatingIt", WorldTestFlags)
bool FSceneGraphMassISMInstanceChangeRecreatesGroupTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableUsageFlagRequirement{TEXT("mass.rendering.ISMRequireMaterialUsageFlags"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// Three instances of one group: one is re-keyed, one is removed, and the third keeps the group alive.
	verse::entity* RekeyedChild = nullptr;
	verse::mesh_component* RekeyedMesh = Fixture.CreateDetachedMeshChild(*this, RekeyedChild);
	verse::entity* RemovedChild = nullptr;
	verse::mesh_component* RemovedMesh = Fixture.CreateDetachedMeshChild(*this, RemovedChild);
	verse::entity* RemainingChild = nullptr;
	verse::mesh_component* RemainingMesh = Fixture.CreateDetachedMeshChild(*this, RemainingChild);
	if (!RekeyedMesh || !RemovedMesh || !RemainingMesh)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the mesh children outside Mass processing succeeds")
		, Fixture.RootEntity->AddEntitiesNative({ RekeyedChild, RemovedChild, RemainingChild }));
	verse::material* Material = CreateWrappedSlotMaterial(true);
	RekeyedMesh->SetMaterial(Material, 0);
	RemovedMesh->SetMaterial(Material, 0);
	RemainingMesh->SetMaterial(Material, 0);

	// The dirty-instance processor subscribes to its signals during initialization, so it must exist before the visual change below raises them.
	// Outered to the test world so its initialization can reach the signal subsystem.
	UMassProcessor* DirtyProcessor = CreateProcessorByPath(*this, Fixture, DirtyInstanceProcessorClassPath, Fixture.WorldWrapper.GetTestWorld());
	UMassProcessor* BatchingProcessor = CreateProcessorByPath(*this, Fixture, BatchingProcessorClassPath);
	UMassProcessor* CreateProcessor = CreateProcessorByPath(*this, Fixture, CreateProcessorClassPath);
	if (!DirtyProcessor || !BatchingProcessor || !CreateProcessor)
	{
		return false;
	}

	RunProcessor(Fixture, BatchingProcessor);
	const FMassRenderISMLinkFragment* RekeyedLink = UE::SceneGraphAPI::Mass::GetEntityView(RekeyedChild).GetConstSharedFragmentDataPtr<FMassRenderISMLinkFragment>();
	const FMassRenderISMLinkFragment* RemovedLink = UE::SceneGraphAPI::Mass::GetEntityView(RemovedChild).GetConstSharedFragmentDataPtr<FMassRenderISMLinkFragment>();
	const FMassRenderISMLinkFragment* RemainingLink = UE::SceneGraphAPI::Mass::GetEntityView(RemainingChild).GetConstSharedFragmentDataPtr<FMassRenderISMLinkFragment>();
	UTEST_NOT_NULL(TEXT("The re-keyed mesh batches into an ISM group"), RekeyedLink);
	UTEST_NOT_NULL(TEXT("The removed mesh batches into an ISM group"), RemovedLink);
	UTEST_NOT_NULL(TEXT("The remaining mesh batches into an ISM group"), RemainingLink);
	const FMassEntityHandle GroupHandle = RemainingLink->LinkedEntityHandle;
	UTEST_TRUE(TEXT("The three meshes share one group"), RekeyedLink->LinkedEntityHandle == GroupHandle && RemovedLink->LinkedEntityHandle == GroupHandle);

	FMassEntityManager& EntityManager = *Fixture.EntityManager;
	const auto IsGroupTagged = [&EntityManager, GroupHandle]()
	{
		return EntityManager.IsEntityValid(GroupHandle) && FMassEntityView(EntityManager, GroupHandle).HasTag<FMassSceneProxyCreatedTag>();
	};
	// A create waits while the group's PSOs compile, so the pass runs until the group is tagged.
	const auto RunCreatePassUntilGroupIsTagged = [&Fixture, CreateProcessor, &IsGroupTagged]()
	{
		constexpr int32 MaxPassRuns = 500;
		constexpr float SecondsBetweenPassRuns = 0.005f;
		for (int32 PassRun = 0; PassRun < MaxPassRuns; ++PassRun)
		{
			RunProcessor(Fixture, CreateProcessor);
			FlushRenderingCommands();
			if (IsGroupTagged())
			{
				return true;
			}
			FPlatformProcess::Sleep(SecondsBetweenPassRuns);
		}
		return false;
	};
	const auto CheckGroupAwaitsRecreate = [this, &EntityManager, GroupHandle, &IsGroupTagged](const TCHAR* When)
	{
		if (!EntityManager.IsEntityValid(GroupHandle))
		{
			AddError(FString::Printf(TEXT("%s: the group is gone"), When));
			return;
		}
		const FMassPrimitiveRenderStateHelper& GroupHelper = FMassEntityView(EntityManager, GroupHandle)
			.GetFragmentData<FMassPrimitiveRenderStateFragment>().GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();
		TestFalse(FString::Printf(TEXT("%s: the group is back in the create query"), When), IsGroupTagged());
		TestFalse(FString::Printf(TEXT("%s: the group holds no render state"), When), GroupHelper.IsRenderStateCreated());
		TestFalse(FString::Printf(TEXT("%s: the group is not invalidated, so no RenderStateDirty rebuild is pending"), When), GroupHelper.IsRenderStateDirty());
	};

	// Without a rendering RHI the gate refuses every create, so a tagged group holds nothing and the recreate has nothing live to release.
	const auto CheckTaggedGroupHoldsRenderState = [this, &EntityManager, GroupHandle](const TCHAR* When)
	{
		if (!FApp::CanEverRender())
		{
			return;
		}
		const FMassPrimitiveRenderStateHelper& GroupHelper = FMassEntityView(EntityManager, GroupHandle)
			.GetFragmentData<FMassPrimitiveRenderStateFragment>().GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();
		TestTrue(FString::Printf(TEXT("%s: the tagged group holds render state"), When), GroupHelper.IsRenderStateCreated());
	};

	UTEST_TRUE(TEXT("The create pass tags the group"), RunCreatePassUntilGroupIsTagged());
	CheckTaggedGroupHoldsRenderState(TEXT("Before the re-key"));

	// Swaps the visualization shared fragment and raises MeshVisualPropertyChanged on the entity.
	// The dirty-instance processor answers with a re-key.
	RekeyedMesh->SetCastShadow(!RekeyedMesh->GetCastShadow());
	RunProcessor(Fixture, DirtyProcessor);
	UTEST_NULL(TEXT("The visual change unlinks the instance from the group")
		, UE::SceneGraphAPI::Mass::GetEntityView(RekeyedChild).GetFragmentDataPtr<FMassRenderISMInstanceFragment>());
	CheckGroupAwaitsRecreate(TEXT("After a re-key"));

	UTEST_TRUE(TEXT("The create pass tags the group again"), RunCreatePassUntilGroupIsTagged());
	CheckTaggedGroupHoldsRenderState(TEXT("After the re-key recreate"));

	UTEST_TRUE(TEXT("Removing a mesh child from the scene succeeds"), Fixture.RootEntity->RemoveEntitiesNative({ RemovedChild }));
	// The removal defers the destroy to the next command flush, where the ISM destroy observer runs.
	EntityManager.FlushCommands();
	CheckGroupAwaitsRecreate(TEXT("After a removal"));

	UTEST_TRUE(TEXT("The create pass tags the group once more"), RunCreatePassUntilGroupIsTagged());
	CheckTaggedGroupHoldsRenderState(TEXT("After the removal recreate"));
	return true;
}

#if WITH_EDITOR
//-----------------------------------------------------------------------------
// Inside the end-of-frame update window the editor object-cache queue defers the notify a proxy creation emits, and the drain can land after the entity is gone.
// A released helper reports no mesh, so the drain drops its entry instead of resolving the dead entity.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassObjectCacheDrainAfterRemovalTest, TEST_NAME_ROOT ".RenderState.ObjectCacheDrainAfterRemoval", WorldTestFlags)
bool FSceneGraphMassObjectCacheDrainAfterRemovalTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("No rendering RHI: no proxy is ever created, so nothing reaches the object cache and the test is skipped"));
		return true;
	}
	// The drain under test is the permanent reverse lookup's.
	// The other modes compute the lookup from UObject components, which the helper is not.
	const IConsoleVariable* ReverseLookupMode = IConsoleManager::Get().FindConsoleVariable(TEXT("Editor.ObjectReverseLookupMode"));
	if (ReverseLookupMode == nullptr || ReverseLookupMode->GetInt() != 1)
	{
		AddInfo(TEXT("Editor.ObjectReverseLookupMode is not the permanent mode, so there is no cached entry to drain and the test is skipped"));
		return true;
	}

	const UE::Mass::Test::FInProgressTestScope TestScope;
	// Pinned so the mesh takes the per-entity primitive path, whose helper registers with the editor's mesh-to-component lookup.
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, SceneGraphTestFixtures::CubeMeshAssetPath);
	UTEST_NOT_NULL(TEXT("The engine cube loads"), Mesh);
	UTEST_TRUE(TEXT("Adding the mesh child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	// The Setup stage lands the render-state fragment on a later flush than the entity's creation, so the proxy takes a few frames.
	constexpr int32 MaxFramesToProxy = 8;
	FMassPrimitiveRenderStateHelper* HelperPtr = nullptr;
	for (int32 Frame = 0; Frame < MaxFramesToProxy && HelperPtr == nullptr; ++Frame)
	{
		Fixture.TickWorldAndSendEndOfFrameUpdates();
		FMassPrimitiveRenderStateFragment* RenderStateFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassPrimitiveRenderStateFragment>();
		if (RenderStateFragment != nullptr && RenderStateFragment->HasRenderStateHelper())
		{
			FMassPrimitiveRenderStateHelper& Candidate = RenderStateFragment->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();
			HelperPtr = Candidate.IsRenderStateCreated() ? &Candidate : nullptr;
		}
	}
	UTEST_NOT_NULL(TEXT("The end-of-frame passes gave the mesh a proxy"), HelperPtr);
	FMassPrimitiveRenderStateHelper& Helper = *HelperPtr;

	// The helper as the lookup holds it: the release queue keeps it allocated past the end of the frame after its release, so the drain-facing reads below are safe.
	const IPrimitiveComponent* const HelperInterface = &Helper;
	const auto FindHelperInLookup = [Mesh, HelperInterface]() -> IStaticMeshComponent*
	{
		FObjectCacheContextScope CacheScope;
		for (IStaticMeshComponent* Component : CacheScope.GetContext().GetStaticMeshComponents(Mesh))
		{
			if (Component->GetPrimitiveComponentInterface() == HelperInterface)
			{
				return Component;
			}
		}
		return nullptr;
	};
	IStaticMeshComponent* const HelperAsStaticMeshComponent = FindHelperInLookup();
	UTEST_NOT_NULL(TEXT("The created proxy registered the helper under its mesh"), HelperAsStaticMeshComponent);
	UTEST_EQUAL(TEXT("The registered helper reports its mesh"), HelperAsStaticMeshComponent->GetStaticMesh(), Mesh);

	// The window: the queue opens, the proxy is rebuilt inside it, the entity leaves the scene and its deferred destroy flushes inside it, and the queue drains after.
	bool bQueueOpen = true;
	FObjectCacheEventSink::BeginQueueNotifyEvents();
	ON_SCOPE_EXIT
	{
		if (bQueueOpen)
		{
			FObjectCacheEventSink::EndQueueNotifyEvents();
		}
	};
	Helper.MarkRenderStateDirty();
	// The pass alone: the world's own end-of-frame send would open the object-cache queue a second time.
	UMassEndOfFrameSubsystem* EndOfFrameSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassEndOfFrameSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has the Mass end-of-frame subsystem"), EndOfFrameSubsystem);
	EndOfFrameSubsystem->SendEndOfFrameUpdates();
	UTEST_TRUE(TEXT("The passes rebuilt the proxy inside the window"), Helper.IsRenderStateCreated());
	const FMassEntityHandle EntityHandle = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetEntity();
	UTEST_TRUE(TEXT("Removing the mesh child from the scene succeeds"), Fixture.RootEntity->RemoveEntitiesNative({ Child }));
	// The removal defers the destroy to the next command flush, which the next end-of-frame pass's stage boundary provides.
	EndOfFrameSubsystem->SendEndOfFrameUpdates();
	UTEST_FALSE(TEXT("The end-of-frame pass's flush destroyed the Mass entity"), Fixture.EntityManager->IsEntityValid(EntityHandle));
	// What the queued change notify reads at the drain, on a helper whose entity is gone.
	UTEST_NULL(TEXT("The released helper reports no mesh"), HelperAsStaticMeshComponent->GetStaticMesh());
	bQueueOpen = false;
	FObjectCacheEventSink::EndQueueNotifyEvents();

	UTEST_NULL(TEXT("The drain dropped the released helper from its mesh's lookup"), FindHelperInLookup());
	return true;
}
#endif // WITH_EDITOR

} // namespace SceneGraphMassTests::Rendering

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
