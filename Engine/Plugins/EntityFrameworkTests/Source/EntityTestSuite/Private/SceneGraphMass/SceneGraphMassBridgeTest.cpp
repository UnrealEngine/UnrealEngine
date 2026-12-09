// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MassCommonFragments.h"
#include "MassEngineTypes.h"
#include "MassSignalSubsystem.h"
#include "Materials/Material.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassRenderTransformFragments.h"
#include "MeshEntityComponent.h"
#include "Misc/ScopeExit.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphMassTestTypes.h"
#include "SceneGraphTestFixtures.h"
#include "SceneTypes.h"
#include "Tests/AutomationCommon.h"
#include "TransformEntityComponent.h"
#include "UObject/Package.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass"

// Coverage for the SceneGraph to Mass bridge: entities created or mutated while Mass is processing (e.g., from actor tick code running in parallel with Mass processors)
// must use the deferred Mass API instead of the synchronous FMassEntityManager functions, which check IsProcessing() == false.
// The two ReproLegacyAssert scenarios reproduce the failure with SceneGraph.Mass.DeferWhileProcessing disabled
// (the legacy behavior, surfaced as an expected automation error instead of a crash); the rest validate the deferred behavior at its default.
// The PendingDestroy scenario covers the teardown gating: element removals no-op between MarkMassEntityPendingDestroy and DestroyMassEntity.
// LateComponentAddBuildsEntity covers the reentrance gating: a contribution made while adding components to an in-scene entity must still build the Mass entity.
namespace SceneGraphMassTests::Bridge
{

using SceneGraphTestFixtures::FScopedBoolCVar;
using SceneGraphTestFixtures::FSceneGraphMassTestFixture;
using SceneGraphTestFixtures::WorldTestFlags;

//-----------------------------------------------------------------------------
// Baseline: outside Mass processing the entity is still built synchronously, immediately visible to the caller (no behavior change from the deferral).
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassSyncCreationTest, TEST_NAME_ROOT ".SyncCreationImmediate", WorldTestFlags)
bool FSceneGraphMassSyncCreationTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = Fixture.CreateContributingChild(*this);
	if (!Child)
	{
		return false;
	}

	// Mid-build signal coverage: a creation observer raises a signal from inside the synchronous build
	// (Signal()'s handle fallback admits that window), and the build delivers it after the initial values are
	// applied. The listener captures the transform at delivery time to pin the post-initialization ordering.
	const FName MidBuildSignalName(TEXT("SceneGraphMassMidBuildTestSignal"));
	UEntityMassSignalOnCreationTestProcessor* MidBuildObserver = NewObject<UEntityMassSignalOnCreationTestProcessor>();
	MidBuildObserver->SignalToRaise = MidBuildSignalName;
	MidBuildObserver->EntityToSignal = Child;
	// No explicit CallInitialize: AddObserverInstance initializes the processor itself.
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(MidBuildObserver);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(MidBuildObserver);
	};

	int32 MidBuildSignalCount = 0;
	FVector LocationAtDelivery = FVector::ZeroVector;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle MidBuildSignalHandle = SignalSubsystem->GetSignalDelegateByName(MidBuildSignalName).AddLambda(
		[&MidBuildSignalCount, &LocationAtDelivery, EntityManager = Fixture.EntityManager](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			for (const FMassEntityHandle EntityHandle : Entities)
			{
				++MidBuildSignalCount;
				if (const FTransformFragment* Transform = EntityManager->GetFragmentDataPtr<FTransformFragment>(EntityHandle))
				{
					LocationAtDelivery = Transform->GetTransform().GetLocation();
				}
			}
		});
	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(MidBuildSignalName).Remove(MidBuildSignalHandle);
	};

	UTEST_TRUE(TEXT("Adding an entity outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The Mass entity is built immediately on the synchronous path"), View.IsValid());
	const FTransformFragment* Fragment = View.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The initial transform fragment is present"), Fragment);
	UTEST_TRUE(TEXT("The initial transform value is applied"), Fragment->GetTransform().Equals(Fixture.InitialTransform));
	UTEST_EQUAL(TEXT("The signal raised from the creation observer is delivered exactly once by the build"), MidBuildSignalCount, 1);
	UTEST_EQUAL(TEXT("The mid-build signal is delivered after the initial values are applied"), LocationAtDelivery, Fixture.InitialTransform.GetLocation());
	return true;
}

//-----------------------------------------------------------------------------
// A component added to an entity already in the scene contributes during NotifyInitialized,
// where the reentrance state hides IsInScene() from the late-creation branch.
// The add itself must consume the accumulated state and build the Mass entity.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLateComponentAddTest, TEST_NAME_ROOT ".LateComponentAddBuildsEntity", WorldTestFlags)
bool FSceneGraphMassLateComponentAddTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// CreateEntityNative scene-adds immediately, so the child reaches the scene componentless: its own AddedToScene pass finds no accumulated state and leaves none behind.
	verse::entity* Child = Fixture.RootEntity->CreateEntityNative<verse::entity>();
	UTEST_NOT_NULL(TEXT("The componentless child is created"), Child);
	UTEST_TRUE(TEXT("The componentless child is in the scene"), Child->IsInScene());
	UTEST_FALSE(TEXT("The componentless child has no Mass entity"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Child, NAME_None, RF_Transient);
	UTEST_TRUE(TEXT("Adding a transform component to the in-scene entity succeeds"), Child->AddComponentsNative({ TransformComponent }));

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The contribution made during the add builds the Mass entity"), View.IsValid());
	UTEST_NOT_NULL(TEXT("The transform fragment contributed during the add is present"), View.GetFragmentDataPtr<FTransformFragment>());
	return true;
}

//-----------------------------------------------------------------------------
// Legacy creation repro: with the deferral rolled back,
// adding an entity to the scene during Mass processing calls the synchronous BatchCreateReservedEntities and trips the sync-API check.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassCreationDuringProcessingReproTest, TEST_NAME_ROOT ".CreationDuringProcessing.ReproLegacyAssert", WorldTestFlags)
bool FSceneGraphMassCreationDuringProcessingReproTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar DisableDeferral{TEXT("SceneGraph.Mass.DeferWhileProcessing"), false};

	AddExpectedError(TEXT("Synchronous API function"), EAutomationExpectedErrorFlags::Contains, 1);

	verse::entity* Child = Fixture.CreateContributingChild(*this);
	if (!Child)
	{
		return false;
	}
	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		// The scene add itself succeeds; only the Mass build inside it trips the expected sync-API error.
		UTEST_TRUE(TEXT("Adding an entity during Mass processing succeeds on the legacy path"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	}
	Fixture.EntityManager->FlushCommands();

	UTEST_FALSE(TEXT("No Mass entity is built on the legacy path"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	return true;
}

//-----------------------------------------------------------------------------
// Deferred creation: adding an entity to the scene during Mass processing defers the build to the command flush.
// While pending, the view is invalid and contributions keep accumulating - mirroring the inventory stack that mutates the item entity right after adding it -
// and the build consumes the final composition, including the initial fragment values.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassDeferredCreationTest, TEST_NAME_ROOT ".CreationDuringProcessing.DeferredBuild", WorldTestFlags)
bool FSceneGraphMassDeferredCreationTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = Fixture.CreateContributingChild(*this);
	if (!Child)
	{
		return false;
	}

	// Observe the delivery of the signal queued while the build is pending: the build emits it at the flush.
	const FName TestSignalName(TEXT("SceneGraphMassTestSignal"));
	int32 SignalReceivedCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle SignalHandle = SignalSubsystem->GetSignalDelegateByName(TestSignalName).AddLambda(
		[&SignalReceivedCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			SignalReceivedCount += Entities.Num();
		});

	// The delegate captures the stack-local counter by reference and the subsystem outlives this scope: unbind on every return path.
	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(TestSignalName).Remove(SignalHandle);
	};

	// UTEST_* inside the scope below returns early from RunTest on failure,
	// which would skip the flush and leave deferred commands outstanding while the fixture tears the world down; runs before the fixture is destroyed.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		UTEST_TRUE(TEXT("Adding an entity during Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

		UTEST_TRUE(TEXT("The aggregator state exists while the build is pending"), UE::SceneGraphAPI::Mass::HasMassState(Child));
		UTEST_FALSE(TEXT("The entity view is invalid while the build is pending"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

		// Same-stack contributions while the build is pending.
		UE::SceneGraphAPI::Mass::AddTag<FMassRenderISMCandidateTag>(Child);
		UE::SceneGraphAPI::Mass::Signal(Child, TestSignalName);
		UTEST_EQUAL(TEXT("The signal is queued, not delivered, while the build is pending"), SignalReceivedCount, 0);
	}
	Fixture.EntityManager->FlushCommands();

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The Mass entity is built at the command flush"), View.IsValid());
	UTEST_TRUE(TEXT("The tag added while the build was pending is part of the final composition"), View.HasTag<FMassRenderISMCandidateTag>());
	UTEST_EQUAL(TEXT("The signal queued while the build was pending is delivered once by the build"), SignalReceivedCount, 1);
	const FTransformFragment* Fragment = View.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present"), Fragment);
	UTEST_TRUE(TEXT("The initial transform value is applied by the deferred build"), Fragment->GetTransform().Equals(Fixture.InitialTransform));
	return true;
}

//-----------------------------------------------------------------------------
// A signal raised while the state is still Accumulating (component initialization runs before the entity requests its Mass creation,
// e.g. mesh_component::RefreshMaterialCache signals MeshVisualPropertyChanged from OnInitializedInternal) queues like any other
// pre-creation contribution and is delivered once by the build.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAccumulatingSignalTest, TEST_NAME_ROOT ".ComponentInitialization.SignalBeforeCreationQueues", WorldTestFlags)
bool FSceneGraphMassAccumulatingSignalTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = Fixture.CreateContributingChild(*this);
	if (!Child)
	{
		return false;
	}

	const FName TestSignalName(TEXT("SceneGraphMassTestSignal"));
	int32 SignalReceivedCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle SignalHandle = SignalSubsystem->GetSignalDelegateByName(TestSignalName).AddLambda(
		[&SignalReceivedCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			SignalReceivedCount += Entities.Num();
		});

	// The delegate captures the stack-local counter by reference and the subsystem outlives this scope: unbind on every return path.
	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(TestSignalName).Remove(SignalHandle);
	};

	// A contribution guarantees the aggregator exists in the Accumulating phase, mirroring component initialization order.
	UE::SceneGraphAPI::Mass::AddTag<FMassRenderISMCandidateTag>(Child);
	UTEST_TRUE(TEXT("The aggregator state exists before the entity is added to the scene"), UE::SceneGraphAPI::Mass::HasMassState(Child));
	UE::SceneGraphAPI::Mass::Signal(Child, TestSignalName);
	UTEST_EQUAL(TEXT("The signal is queued, not delivered, while the state is accumulating"), SignalReceivedCount, 0);

	UTEST_TRUE(TEXT("Adding the entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	Fixture.EntityManager->FlushCommands();

	UTEST_TRUE(TEXT("The Mass entity is built"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	UTEST_EQUAL(TEXT("The signal queued while accumulating is delivered once by the build"), SignalReceivedCount, 1);
	return true;
}

//-----------------------------------------------------------------------------
// Pending-composition write policy: AddFragmentInstance is a setter, so the latest write wins as on a live entity.
// AddInitializationFragment is an ownership claim,
// so a second staging of the same type with a different value is reported and the first value kept.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassPendingWritePolicyTest, TEST_NAME_ROOT ".ComponentInitialization.PendingWritePolicy", WorldTestFlags)
bool FSceneGraphMassPendingWritePolicyTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	FTransformFragment UpdatedFragment;
	UpdatedFragment.SetTransform(Fixture.UpdatedTransform);

	verse::entity* SetterChild = Fixture.CreateContributingChild(*this);
	if (!SetterChild)
	{
		return false;
	}
	UE::SceneGraphAPI::Mass::AddFragmentInstance(SetterChild, FConstStructView::Make(UpdatedFragment));

	verse::entity* ClaimChild = Fixture.CreateContributingChild(*this);
	if (!ClaimChild)
	{
		return false;
	}
	// Exactly one report: the conflicting value below is reported, the identical restaging after it is not.
	AddExpectedErrorPlain(TEXT("staged twice with different values"), EAutomationExpectedErrorFlags::Contains, 1);
	UE::SceneGraphAPI::Mass::AddInitializationFragment(ClaimChild, FConstStructView::Make(UpdatedFragment));
	Fixture.AddTransformContribution(ClaimChild);

	UTEST_TRUE(TEXT("Adding the setter child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ SetterChild }));
	UTEST_TRUE(TEXT("Adding the claim child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ ClaimChild }));

	const FMassEntityView SetterView = UE::SceneGraphAPI::Mass::GetEntityView(SetterChild);
	UTEST_TRUE(TEXT("The setter child's Mass entity is built"), SetterView.IsValid());
	const FTransformFragment* SetterFragment = SetterView.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The setter child carries a transform fragment"), SetterFragment);
	UTEST_TRUE(TEXT("The setter write replaced the staged transform"), SetterFragment->GetTransform().Equals(Fixture.UpdatedTransform));

	const FMassEntityView ClaimView = UE::SceneGraphAPI::Mass::GetEntityView(ClaimChild);
	UTEST_TRUE(TEXT("The claim child's Mass entity is built"), ClaimView.IsValid());
	const FTransformFragment* ClaimFragment = ClaimView.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The claim child carries a transform fragment"), ClaimFragment);
	UTEST_TRUE(TEXT("The first staged transform survives a conflicting second staging"), ClaimFragment->GetTransform().Equals(Fixture.InitialTransform));
	return true;
}

//-----------------------------------------------------------------------------
// Legacy live-mutation repro: with the deferral rolled back, mutating a live entity during Mass processing calls the synchronous AddTagToEntity and trips the sync-API check.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassLiveMutationDuringProcessingReproTest, TEST_NAME_ROOT ".LiveMutationDuringProcessing.ReproLegacyAssert", WorldTestFlags)
bool FSceneGraphMassLiveMutationDuringProcessingReproTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}
	const FScopedBoolCVar DisableDeferral{TEXT("SceneGraph.Mass.DeferWhileProcessing"), false};

	AddExpectedError(TEXT("Synchronous API function"), EAutomationExpectedErrorFlags::Contains, 1);

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		UE::SceneGraphAPI::Mass::AddTag<FMassRenderISMCandidateTag>(Child);
	}
	Fixture.EntityManager->FlushCommands();

	UTEST_FALSE(TEXT("The tag is not applied on the legacy path"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassRenderISMCandidateTag>());
	return true;
}

//-----------------------------------------------------------------------------
// Deferred live mutation: mutations on a live entity during Mass processing are routed through deferred commands and applied at the flush,
// preserving call order (a RemoveTag pushed between two AddTags must not be reordered around them).
// Also covers the deferred const-shared paths, whose bool result is optimistic while Mass is processing.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassDeferredLiveMutationTest, TEST_NAME_ROOT ".LiveMutationDuringProcessing.DeferredMutation", WorldTestFlags)
bool FSceneGraphMassDeferredLiveMutationTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	// UTEST_* inside the scope below returns early from RunTest on failure,
	// which would skip the flush and leave deferred commands outstanding while the fixture tears the world down; runs before the fixture is destroyed.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();

		FTransformFragment TransformFragment;
		TransformFragment.SetTransform(Fixture.UpdatedTransform);
		UE::SceneGraphAPI::Mass::AddFragmentInstance(Child, FConstStructView::Make(TransformFragment));

		// Add, remove, add: in-order execution leaves the tag present; type-grouped execution (adds then removes) would leave it absent.
		UE::SceneGraphAPI::Mass::AddTag<FMassRenderISMCandidateTag>(Child);
		UE::SceneGraphAPI::Mass::RemoveTag<FMassRenderISMCandidateTag>(Child);
		UE::SceneGraphAPI::Mass::AddTag<FMassRenderISMCandidateTag>(Child);

		const FTransformFragment* PendingFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
		UTEST_NOT_NULL(TEXT("The transform fragment is present before the flush"), PendingFragment);
		UTEST_FALSE(TEXT("The transform update is not visible before the flush"), PendingFragment->GetTransform().Equals(Fixture.UpdatedTransform));

		// Deferred const-shared add: the result is optimistic while Mass is processing, the value lands at the flush.
		FMassPhysicsCollisionSettingsFragment CollisionSettings;
		CollisionSettings.CollisionType = ECollisionEnabled::QueryOnly;
		UTEST_TRUE(TEXT("The deferred const shared fragment add reports success")
			, UE::SceneGraphAPI::Mass::AddConstFragmentToShare(Child, FInstancedStruct::Make(CollisionSettings)));
	}
	Fixture.EntityManager->FlushCommands();

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The Mass entity view is valid"), View.IsValid());
	const FTransformFragment* Fragment = View.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the flush"), Fragment);
	UTEST_TRUE(TEXT("The transform update queued during processing is applied at the flush"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));
	UTEST_TRUE(TEXT("The tag mutations are applied in call order (add, remove, add leaves the tag present)"), View.HasTag<FMassRenderISMCandidateTag>());
	const FMassPhysicsCollisionSettingsFragment* SharedSettings = View.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
	UTEST_NOT_NULL(TEXT("The const shared fragment added during processing is present after the flush"), SharedSettings);
	UTEST_EQUAL(TEXT("The const shared fragment carries the deferred value"), SharedSettings->CollisionType.GetValue(), ECollisionEnabled::QueryOnly);

	// Deferred const-shared removal on a fresh window: reported optimistically, applied at the flush.
	// The function-scope ON_SCOPE_EXIT above already flushes on every early return.
	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		UTEST_TRUE(TEXT("The deferred const shared fragment removal reports success")
			, UE::SceneGraphAPI::Mass::RemoveConstFragmentToShare<FMassPhysicsCollisionSettingsFragment>(Child));
	}
	Fixture.EntityManager->FlushCommands();

	UTEST_NULL(TEXT("The const shared fragment removed during processing is gone after the flush")
		, UE::SceneGraphAPI::Mass::GetEntityView(Child).GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>());
	return true;
}

//-----------------------------------------------------------------------------
// Destroy before the flush: an entity added to and removed from the scene within the same processing window
// must cancel the pending build and release the reserved handle without leaking a Mass entity.
// A second window re-adds the entity after a cancel: the stale Create command must release the first
// reservation (handle mismatch) while the fresh Create command builds the entity.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassDeferredCreationCanceledTest, TEST_NAME_ROOT ".CreationDuringProcessing.DestroyBeforeFlush", WorldTestFlags)
bool FSceneGraphMassDeferredCreationCanceledTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// Prime the entity storage with one live entity so the count baseline is meaningful:
	// the debug count reads -1 on untouched storage (index 0 is a reserved invalid slot) and page growth from the first reservation would skew an absolute comparison.
	verse::entity* LiveChild = Fixture.CreateLiveChild(*this);
	if (!LiveChild)
	{
		return false;
	}
#if WITH_MASSENTITY_DEBUG
	const int32 BaselineEntityCount = Fixture.EntityManager->DebugGetEntityCount();
#endif // WITH_MASSENTITY_DEBUG

	verse::entity* Child = Fixture.CreateContributingChild(*this);
	if (!Child)
	{
		return false;
	}
	// UTEST_* inside the scope below returns early from RunTest on failure,
	// which would skip the flush and leave deferred commands outstanding while the fixture tears the world down; runs before the fixture is destroyed.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		UTEST_TRUE(TEXT("Adding an entity during Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
		UTEST_TRUE(TEXT("Removing the entity within the same processing window succeeds"), Child->RemoveFromParentNative());
	}
	Fixture.EntityManager->FlushCommands();

	UTEST_FALSE(TEXT("No Mass entity exists after the canceled build"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
#if WITH_MASSENTITY_DEBUG
	UTEST_EQUAL(TEXT("The reserved handle was released (no leaked entity)"), Fixture.EntityManager->DebugGetEntityCount(), BaselineEntityCount);
#endif // WITH_MASSENTITY_DEBUG

	// Cancel-then-rebuild within one window: the stale Create command sees a mismatching handle and only
	// releases its reservation, while the fresh Create command builds the entity.
	// The contribution is re-added after each remove: removing uninitializes the detached entity and resets its Mass state.
	// The function-scope ON_SCOPE_EXIT above already flushes on every early return.
	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		Fixture.AddTransformContribution(Child);
		UTEST_TRUE(TEXT("Adding the entity again during Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
		UTEST_TRUE(TEXT("Removing the entity again within the same processing window succeeds"), Child->RemoveFromParentNative());
		Fixture.AddTransformContribution(Child);
		UTEST_TRUE(TEXT("Re-adding the entity within the same processing window succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	}
	Fixture.EntityManager->FlushCommands();

	UTEST_TRUE(TEXT("The Mass entity is built after the cancel-then-rebuild window"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
#if WITH_MASSENTITY_DEBUG
	UTEST_EQUAL(TEXT("Exactly one entity was built and the canceled reservation was released"), Fixture.EntityManager->DebugGetEntityCount(), BaselineEntityCount + 1);
#endif // WITH_MASSENTITY_DEBUG
	return true;
}

//-----------------------------------------------------------------------------
// The pending-destroy window sits on every entity's destruction path: after MarkMassEntityPendingDestroy,
// element removals on the built entity no-op (the batched destroy drops the composition wholesale),
// DestroyMassEntity clears the flag, and a re-created entity honors removals again.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassPendingDestroyGatingTest, TEST_NAME_ROOT ".PendingDestroy.GatesRemovalsUntilDestroy", WorldTestFlags)
bool FSceneGraphMassPendingDestroyGatingTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	UE::SceneGraphAPI::Mass::AddTag<FMassRenderISMCandidateTag>(Child);
	UTEST_TRUE(TEXT("The tag is applied before the mark"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassRenderISMCandidateTag>());

	// A failed UTEST between the mark and the paired destroy returns early;
	// closing the window here keeps the fixture teardown's own mark from tripping the unpaired-mark ensure.
	bool bPendingDestroyWindowOpen = false;
	ON_SCOPE_EXIT
	{
		if (bPendingDestroyWindowOpen)
		{
			UE::SceneGraphAPI::Mass::DestroyMassEntity(Child);
			Fixture.EntityManager->FlushCommands();
		}
	};

	// Open the window directly, as entity::RemovingFromScene does right before the component teardown notifications.
	UE::SceneGraphAPI::Mass::MarkMassEntityPendingDestroy(Child);
	bPendingDestroyWindowOpen = true;

	UE::SceneGraphAPI::Mass::RemoveTag<FMassRenderISMCandidateTag>(Child);
	UTEST_TRUE(TEXT("RemoveTag no-ops inside the pending-destroy window"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassRenderISMCandidateTag>());

	UE::SceneGraphAPI::Mass::RemoveElements<FMassRenderISMCandidateTag>(Child);
	UTEST_TRUE(TEXT("RemoveElements no-ops inside the pending-destroy window"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassRenderISMCandidateTag>());

	// The paired destroy drops the Mass entity (via a deferred command) and clears the flag at its tail.
	UE::SceneGraphAPI::Mass::DestroyMassEntity(Child);
	bPendingDestroyWindowOpen = false;
	Fixture.EntityManager->FlushCommands();
	UTEST_FALSE(TEXT("The Mass entity is gone after the destroy"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	// Full teardown plus re-add: the fresh Mass entity must honor removals again, proving the flag did not stick.
	UTEST_TRUE(TEXT("Removing the entity from its parent succeeds"), Child->RemoveFromParentNative());
	Fixture.AddTransformContribution(Child);
	UTEST_TRUE(TEXT("Re-adding the entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	UTEST_TRUE(TEXT("The re-created Mass entity is live"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	UE::SceneGraphAPI::Mass::AddTag<FMassRenderISMCandidateTag>(Child);
	UTEST_TRUE(TEXT("The tag lands on the re-created entity"), UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassRenderISMCandidateTag>());

	UE::SceneGraphAPI::Mass::RemoveTag<FMassRenderISMCandidateTag>(Child);
	UTEST_FALSE(TEXT("Removals apply again after the destroy cleared the pending-destroy flag")
		, UE::SceneGraphAPI::Mass::GetEntityView(Child).HasTag<FMassRenderISMCandidateTag>());
	return true;
}

/** Counts the entities one signal is delivered for while in scope. */
struct FScopedSignalCounter
{
	FScopedSignalCounter(UMassSignalSubsystem& InSignalSubsystem, const FName InSignalName)
		: SignalSubsystem(InSignalSubsystem)
		, SignalName(InSignalName)
		, Handle(InSignalSubsystem.GetSignalDelegateByName(InSignalName).AddLambda(
			[this](FName, const TConstArrayView<FMassEntityHandle> Entities)
			{
				Num += Entities.Num();
			}))
	{
	}

	~FScopedSignalCounter()
	{
		SignalSubsystem.GetSignalDelegateByName(SignalName).Remove(Handle);
	}

	UE_NONCOPYABLE(FScopedSignalCounter);

	int32 Num = 0;

private:
	UMassSignalSubsystem& SignalSubsystem;
	FName SignalName;
	FDelegateHandle Handle;
};

static const FName OnChangeTestSignalName(TEXT("SceneGraphMassOnChangeTestSignal"));

/** Publishes Transform through SetFragmentsIfChanged, raising the test signal on a change. */
static void PublishTransformIfChanged(const TNotNull<verse::entity*> Entity, const FTransform& Transform)
{
	FTransformFragment Fragment;
	Fragment.SetTransform(Transform);
	UE::SceneGraphAPI::Mass::SetFragmentsIfChanged(Entity, { { FConstStructView::Make(Fragment), OnChangeTestSignalName } });
}

/** Whether the entity's live transform fragment holds Transform. */
static bool HasLiveTransform(const TNotNull<const verse::entity*> Entity, const FTransform& Transform)
{
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Entity);
	const FTransformFragment* Fragment = View.IsValid() ? View.GetFragmentDataPtr<FTransformFragment>() : nullptr;
	return Fragment != nullptr && Fragment->GetTransform().Equals(Transform);
}

//-----------------------------------------------------------------------------
// SetFragmentsIfChanged on a live entity outside Mass processing: the value Mass holds decides, so a same-value write neither writes nor signals.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassFragmentOnChangeSyncTest, TEST_NAME_ROOT ".FragmentOnChange.SyncSkipsSameValue", WorldTestFlags)
bool FSceneGraphMassFragmentOnChangeSyncTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	FScopedSignalCounter Signals(*SignalSubsystem, OnChangeTestSignalName);

	PublishTransformIfChanged(Child, Fixture.InitialTransform);
	UTEST_EQUAL(TEXT("The value the entity already holds raises nothing"), Signals.Num, 0);

	PublishTransformIfChanged(Child, Fixture.UpdatedTransform);
	UTEST_EQUAL(TEXT("A different value raises the signal once"), Signals.Num, 1);
	UTEST_TRUE(TEXT("A different value is written"), HasLiveTransform(Child, Fixture.UpdatedTransform));

	PublishTransformIfChanged(Child, Fixture.UpdatedTransform);
	UTEST_EQUAL(TEXT("The value just written raises nothing"), Signals.Num, 1);
	return true;
}

//-----------------------------------------------------------------------------
// SetFragmentsIfChanged while Mass is processing: the write and its comparison wait for the flush,
// where each queued value is compared against what the writes queued ahead of it left.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassFragmentOnChangeDeferredTest, TEST_NAME_ROOT ".FragmentOnChange.ComparesAtFlushDuringProcessing", WorldTestFlags)
bool FSceneGraphMassFragmentOnChangeDeferredTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	FScopedSignalCounter Signals(*SignalSubsystem, OnChangeTestSignalName);

	// A failed UTEST inside a processing scope returns before its flush.
	// This one runs before the fixture tears the world down.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		PublishTransformIfChanged(Child, Fixture.UpdatedTransform);
		PublishTransformIfChanged(Child, Fixture.UpdatedTransform);
		UTEST_EQUAL(TEXT("Nothing is raised before the flush"), Signals.Num, 0);
		UTEST_TRUE(TEXT("Nothing is written before the flush"), HasLiveTransform(Child, Fixture.InitialTransform));
	}
	Fixture.EntityManager->FlushCommands();
	UTEST_TRUE(TEXT("The queued value is written at the flush"), HasLiveTransform(Child, Fixture.UpdatedTransform));
	UTEST_EQUAL(TEXT("The second write of one window finds the value of the first and raises nothing"), Signals.Num, 1);

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		PublishTransformIfChanged(Child, Fixture.UpdatedTransform);
	}
	Fixture.EntityManager->FlushCommands();
	UTEST_EQUAL(TEXT("A queued write of the value the entity holds raises nothing"), Signals.Num, 1);

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		PublishTransformIfChanged(Child, Fixture.InitialTransform);
		PublishTransformIfChanged(Child, Fixture.UpdatedTransform);
	}
	Fixture.EntityManager->FlushCommands();
	UTEST_EQUAL(TEXT("Two queued writes that each change the value each raise the signal"), Signals.Num, 3);
	UTEST_TRUE(TEXT("The last queued value is the one left"), HasLiveTransform(Child, Fixture.UpdatedTransform));
	return true;
}

//-----------------------------------------------------------------------------
// SetFragmentsIfChanged before the Mass entity is built: the value staged for the creation decides, and the build delivers the signal.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassFragmentOnChangePendingTest, TEST_NAME_ROOT ".FragmentOnChange.PendingComparesStagedValue", WorldTestFlags)
bool FSceneGraphMassFragmentOnChangePendingTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	FScopedSignalCounter Signals(*SignalSubsystem, OnChangeTestSignalName);

	verse::entity* UnchangedChild = Fixture.CreateContributingChild(*this);
	if (!UnchangedChild)
	{
		return false;
	}
	PublishTransformIfChanged(UnchangedChild, Fixture.InitialTransform);
	UTEST_TRUE(TEXT("Adding the unchanged child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ UnchangedChild }));
	UTEST_TRUE(TEXT("The unchanged child is built with its staged value"), HasLiveTransform(UnchangedChild, Fixture.InitialTransform));
	UTEST_EQUAL(TEXT("The staged value raises nothing at the build"), Signals.Num, 0);

	verse::entity* ChangedChild = Fixture.CreateContributingChild(*this);
	if (!ChangedChild)
	{
		return false;
	}
	PublishTransformIfChanged(ChangedChild, Fixture.UpdatedTransform);
	PublishTransformIfChanged(ChangedChild, Fixture.UpdatedTransform);
	UTEST_EQUAL(TEXT("Nothing is delivered before the build"), Signals.Num, 0);
	UTEST_TRUE(TEXT("Adding the changed child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ ChangedChild }));
	UTEST_TRUE(TEXT("The changed child is built with the published value"), HasLiveTransform(ChangedChild, Fixture.UpdatedTransform));
	UTEST_EQUAL(TEXT("The build delivers the signal of the one write that changed the staged value"), Signals.Num, 1);
	return true;
}

//-----------------------------------------------------------------------------
// SetFragmentsIfChanged never adds: a fragment the entity does not carry stays absent in every state, and raises nothing.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassFragmentOnChangeAbsentTest, TEST_NAME_ROOT ".FragmentOnChange.AbsentFragmentIsNotAdded", WorldTestFlags)
bool FSceneGraphMassFragmentOnChangeAbsentTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	FScopedSignalCounter Signals(*SignalSubsystem, OnChangeTestSignalName);

	// A fragment type no test entity carries.
	FMassCustomPrimitiveDataFragment AbsentFragment;
	AbsentFragment.Data.Data.Add(1.0f);
	const auto PublishAbsentFragment = [&AbsentFragment](const TNotNull<verse::entity*> Entity)
	{
		UE::SceneGraphAPI::Mass::SetFragmentsIfChanged(Entity, { { FConstStructView::Make(AbsentFragment), OnChangeTestSignalName } });
	};
	const auto CarriesAbsentFragment = [](const TNotNull<const verse::entity*> Entity)
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Entity);
		return View.IsValid() && View.GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>() != nullptr;
	};

	verse::entity* LiveChild = Fixture.CreateLiveChild(*this);
	if (!LiveChild)
	{
		return false;
	}
	PublishAbsentFragment(LiveChild);
	UTEST_FALSE(TEXT("A live entity is not given the fragment"), CarriesAbsentFragment(LiveChild));

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		PublishAbsentFragment(LiveChild);
	}
	Fixture.EntityManager->FlushCommands();
	UTEST_FALSE(TEXT("A live entity is not given the fragment at the flush"), CarriesAbsentFragment(LiveChild));

	verse::entity* PendingChild = Fixture.CreateContributingChild(*this);
	if (!PendingChild)
	{
		return false;
	}
	PublishAbsentFragment(PendingChild);
	UTEST_TRUE(TEXT("Adding the pending child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ PendingChild }));
	UTEST_TRUE(TEXT("The pending child is built"), UE::SceneGraphAPI::Mass::GetEntityView(PendingChild).IsValid());
	UTEST_FALSE(TEXT("The fragment is not staged for the creation"), CarriesAbsentFragment(PendingChild));

	UTEST_EQUAL(TEXT("A fragment left out raises nothing"), Signals.Num, 0);
	return true;
}

//-----------------------------------------------------------------------------
// SwapConstFragmentToShare raises SignalOnChange where the swap runs, and only when it replaced or added a value.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassSwapSignalOnChangeTest, TEST_NAME_ROOT ".FragmentOnChange.SwapSignalsOnlyOnChange", WorldTestFlags)
bool FSceneGraphMassSwapSignalOnChangeTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	FScopedSignalCounter Signals(*SignalSubsystem, OnChangeTestSignalName);

	const auto SwapCollisionType = [](const TNotNull<verse::entity*> Entity, const ECollisionEnabled::Type CollisionType, bool* bOutChanged = nullptr)
	{
		FMassPhysicsCollisionSettingsFragment Settings;
		Settings.CollisionType = CollisionType;
		UE::SceneGraphAPI::Mass::SwapConstFragmentToShare(Entity, FInstancedStruct::Make(Settings), bOutChanged
			, EMassSharedFragmentSwapNotification::NotifyObservers, OnChangeTestSignalName);
	};

	verse::entity* LiveChild = Fixture.CreateLiveChild(*this);
	if (!LiveChild)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	SwapCollisionType(LiveChild, ECollisionEnabled::QueryOnly);
	UTEST_EQUAL(TEXT("A swap that adds the value raises the signal"), Signals.Num, 1);
	SwapCollisionType(LiveChild, ECollisionEnabled::QueryOnly);
	UTEST_EQUAL(TEXT("A same-value swap raises nothing"), Signals.Num, 1);

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		SwapCollisionType(LiveChild, ECollisionEnabled::QueryOnly);
		SwapCollisionType(LiveChild, ECollisionEnabled::QueryAndPhysics);
		SwapCollisionType(LiveChild, ECollisionEnabled::QueryAndPhysics);
		UTEST_EQUAL(TEXT("Nothing is raised before the flush"), Signals.Num, 1);
	}
	Fixture.EntityManager->FlushCommands();
	UTEST_EQUAL(TEXT("Of three queued swaps only the one that replaces the value raises the signal"), Signals.Num, 2);

	verse::entity* PendingChild = Fixture.CreateContributingChild(*this);
	if (!PendingChild)
	{
		return false;
	}
	bool bChanged = false;
	SwapCollisionType(PendingChild, ECollisionEnabled::QueryOnly, &bChanged);
	UTEST_TRUE(TEXT("Staging a value before the build reports a change"), bChanged);
	SwapCollisionType(PendingChild, ECollisionEnabled::QueryOnly, &bChanged);
	UTEST_FALSE(TEXT("Staging the staged value again reports no change"), bChanged);
	UTEST_TRUE(TEXT("Adding the pending child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ PendingChild }));
	UTEST_EQUAL(TEXT("The build delivers the signal of the one swap that staged a value"), Signals.Num, 3);
	return true;
}

//-----------------------------------------------------------------------------
// A mesh write made while Mass is processing that leaves its fragments as they are raises no MeshVisualPropertyChanged at the flush.
// The slot is given a second wrapper of the material it already shows, so the component republishes identical fragments.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassMeshSameValueWriteTest, TEST_NAME_ROOT ".FragmentOnChange.MeshSameValueWriteDuringProcessingRaisesNothing", WorldTestFlags)
bool FSceneGraphMassMeshSameValueWriteTest::RunTest(const FString& Parameters)
{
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

	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	const auto WrapMaterial = [Material]()
	{
		verse::material* Wrapper = NewObject<verse::material>(Material, NAME_None, RF_Transient);
		Wrapper->SetAssetPath(Material->GetPathName());
		return Wrapper;
	};
	MeshComponent->SetMaterial(WrapMaterial(), 0);

	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	FScopedSignalCounter Signals(*SignalSubsystem, UE::Mass::Signals::MeshVisualPropertyChanged);

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		MeshComponent->SetMaterial(WrapMaterial(), 0);
	}
	Fixture.EntityManager->FlushCommands();
	UTEST_EQUAL(TEXT("A write that leaves the fragments as they are raises nothing at the flush"), Signals.Num, 0);

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		MeshComponent->SetCastShadow(!MeshComponent->GetCastShadow());
	}
	Fixture.EntityManager->FlushCommands();
	UTEST_EQUAL(TEXT("A write that changes the visualization fragment raises the signal once at the flush"), Signals.Num, 1);
	return true;
}

//-----------------------------------------------------------------------------
// A swap made before the Mass entity is built compares against the staged entry the build keeps, the last one of its type.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassSwapComparesLastStagedTest, TEST_NAME_ROOT ".FragmentOnChange.PendingSwapComparesLastStagedValue", WorldTestFlags)
bool FSceneGraphMassSwapComparesLastStagedTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	verse::entity* PendingChild = Fixture.CreateContributingChild(*this);
	if (!PendingChild)
	{
		return false;
	}
	const auto MakeSettings = [](const ECollisionEnabled::Type CollisionType)
	{
		FMassPhysicsCollisionSettingsFragment Settings;
		Settings.CollisionType = CollisionType;
		return FInstancedStruct::Make(Settings);
	};

	// Two staged entries of one type: the build keeps the second.
	UTEST_TRUE(TEXT("Staging the first value succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(PendingChild, MakeSettings(ECollisionEnabled::QueryOnly)));
	UTEST_TRUE(TEXT("Staging the second value succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(PendingChild, MakeSettings(ECollisionEnabled::QueryAndPhysics)));

	bool bChanged = true;
	UE::SceneGraphAPI::Mass::SwapConstFragmentToShare(PendingChild, MakeSettings(ECollisionEnabled::QueryAndPhysics), &bChanged);
	UTEST_FALSE(TEXT("Swapping in the value the build would keep reports no change"), bChanged);
	UE::SceneGraphAPI::Mass::SwapConstFragmentToShare(PendingChild, MakeSettings(ECollisionEnabled::QueryOnly), &bChanged);
	UTEST_TRUE(TEXT("Swapping in the value of the first staged entry reports a change"), bChanged);

	UTEST_TRUE(TEXT("Adding the pending child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ PendingChild }));
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(PendingChild);
	UTEST_TRUE(TEXT("The entity is built"), View.IsValid());
	const FMassPhysicsCollisionSettingsFragment* BuiltSettings = View.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
	UTEST_NOT_NULL(TEXT("The built entity carries the collision settings"), BuiltSettings);
	UTEST_EQUAL(TEXT("The build uses the swapped value"), BuiltSettings->CollisionType, ECollisionEnabled::QueryOnly);
	return true;
}

//-----------------------------------------------------------------------------
// A removal made before the Mass entity is built drops every staged entry of the type.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassPendingRemovalDropsEveryStagedTest, TEST_NAME_ROOT ".FragmentOnChange.PendingRemovalDropsEveryStagedEntry"
	, WorldTestFlags)
bool FSceneGraphMassPendingRemovalDropsEveryStagedTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	verse::entity* PendingChild = Fixture.CreateContributingChild(*this);
	if (!PendingChild)
	{
		return false;
	}
	const auto MakeSettings = [](const ECollisionEnabled::Type CollisionType)
	{
		FMassPhysicsCollisionSettingsFragment Settings;
		Settings.CollisionType = CollisionType;
		return FInstancedStruct::Make(Settings);
	};

	UTEST_TRUE(TEXT("Staging the first value succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(PendingChild, MakeSettings(ECollisionEnabled::QueryOnly)));
	UTEST_TRUE(TEXT("Staging the second value succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(PendingChild, MakeSettings(ECollisionEnabled::QueryAndPhysics)));
	UE::SceneGraphAPI::Mass::RemoveElements<FMassPhysicsCollisionSettingsFragment>(PendingChild);

	UTEST_TRUE(TEXT("Adding the pending child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ PendingChild }));
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(PendingChild);
	UTEST_TRUE(TEXT("The entity is built"), View.IsValid());
	UTEST_NULL(TEXT("The built entity carries no collision settings"), View.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>());
	return true;
}

//-----------------------------------------------------------------------------
// A custom primitive data flush that leaves the data as Mass holds it raises no MeshVisualPropertyChanged.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassCustomPrimitiveDataSameValueTest, TEST_NAME_ROOT ".FragmentOnChange.CustomPrimitiveDataFlushSignalsOnlyOnChange"
	, WorldTestFlags)
bool FSceneGraphMassCustomPrimitiveDataSameValueTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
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
	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	FScopedSignalCounter Signals(*SignalSubsystem, UE::Mass::Signals::MeshVisualPropertyChanged);

	FCustomPrimitiveData* Store = MeshComponent->GetCustomPrimitiveDataForWrite();
	UTEST_NOT_NULL(TEXT("The mesh component exposes a custom primitive data store"), Store);
	const auto GetLiveData = [Child]()
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		const FMassCustomPrimitiveDataFragment* Fragment = View.IsValid() ? View.GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>() : nullptr;
		return Fragment != nullptr ? Fragment->Data.Data : TArray<float>();
	};

	Store->Data = { 0.5f };
	MeshComponent->FlushCustomPrimitiveDataToScene();
	UTEST_EQUAL(TEXT("The first flush adds the fragment and raises the signal"), Signals.Num, 1);
	UTEST_EQUAL(TEXT("The first flush delivers the data"), GetLiveData(), TArray<float>({ 0.5f }));

	MeshComponent->FlushCustomPrimitiveDataToScene();
	UTEST_EQUAL(TEXT("A flush of unchanged data raises nothing"), Signals.Num, 1);

	Store->Data = { 0.75f };
	MeshComponent->FlushCustomPrimitiveDataToScene();
	UTEST_EQUAL(TEXT("A flush of changed data raises the signal"), Signals.Num, 2);
	UTEST_EQUAL(TEXT("The changed data lands"), GetLiveData(), TArray<float>({ 0.75f }));

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		MeshComponent->FlushCustomPrimitiveDataToScene();
	}
	Fixture.EntityManager->FlushCommands();
	UTEST_EQUAL(TEXT("A flush of unchanged data made while Mass is processing raises nothing"), Signals.Num, 2);
	return true;
}

//-----------------------------------------------------------------------------
// A custom primitive data flush made while the mesh is out of the world writes nothing.
// World entry delivers the store.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassCustomPrimitiveDataFlushOutsideWorldTest, TEST_NAME_ROOT ".FragmentOnChange.CustomPrimitiveDataFlushOutsideWorldWritesNothing"
	, WorldTestFlags)
bool FSceneGraphMassCustomPrimitiveDataFlushOutsideWorldTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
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
	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	FCustomPrimitiveData* Store = MeshComponent->GetCustomPrimitiveDataForWrite();
	UTEST_NOT_NULL(TEXT("The mesh component exposes a custom primitive data store"), Store);
	const auto GetLiveFragment = [Child]()
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		return View.IsValid() ? View.GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>() : nullptr;
	};

	// A disabled mesh leaves the world and keeps its Mass entity.
	MeshComponent->Disable();
	UTEST_TRUE(TEXT("The disabled mesh keeps its Mass entity"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	Store->Data = { 0.5f };
	MeshComponent->FlushCustomPrimitiveDataToScene();
	UTEST_NULL(TEXT("A flush made out of the world adds no fragment"), GetLiveFragment());

	MeshComponent->Enable();
	const FMassCustomPrimitiveDataFragment* Fragment = GetLiveFragment();
	UTEST_NOT_NULL(TEXT("World entry delivers the store"), Fragment);
	UTEST_EQUAL(TEXT("World entry delivers the flushed data"), Fragment->Data.Data, TArray<float>({ 0.5f }));
	return true;
}

//-----------------------------------------------------------------------------
// A render transform override set again to the transform Mass holds raises no RenderTransformChanged.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderTransformOverrideSameValueTest, TEST_NAME_ROOT ".FragmentOnChange.RenderTransformOverrideSignalsOnlyOnChange"
	, WorldTestFlags)
bool FSceneGraphMassRenderTransformOverrideSameValueTest::RunTest(const FString& Parameters)
{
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

	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	FScopedSignalCounter Signals(*SignalSubsystem, UE::Mass::Signals::RenderTransformChanged);

	const FTransform FirstOverride(FVector(100.0, 0.0, 0.0));
	const FTransform SecondOverride(FVector(0.0, 200.0, 0.0));
	const auto GetLiveOverride = [Child]()
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		const FMassMeshRenderTransformOverrideFragment* Fragment = View.IsValid() ? View.GetFragmentDataPtr<FMassMeshRenderTransformOverrideFragment>() : nullptr;
		return Fragment != nullptr ? Fragment->Transform : FTransform::Identity;
	};

	MeshComponent->SetRenderTransformOverride(FirstOverride);
	const int32 NumAfterFirstOverride = Signals.Num;
	UTEST_TRUE(TEXT("The first override raises the signal"), NumAfterFirstOverride > 0);
	UTEST_TRUE(TEXT("The first override lands"), GetLiveOverride().Equals(FirstOverride));

	MeshComponent->SetRenderTransformOverride(FirstOverride);
	UTEST_EQUAL(TEXT("The same override set again raises nothing"), Signals.Num, NumAfterFirstOverride);

	MeshComponent->SetRenderTransformOverride(SecondOverride);
	UTEST_EQUAL(TEXT("A changed override raises the signal once"), Signals.Num, NumAfterFirstOverride + 1);
	UTEST_TRUE(TEXT("The changed override lands"), GetLiveOverride().Equals(SecondOverride));

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		MeshComponent->SetRenderTransformOverride(SecondOverride);
	}
	Fixture.EntityManager->FlushCommands();
	UTEST_EQUAL(TEXT("The same override set while Mass is processing raises nothing"), Signals.Num, NumAfterFirstOverride + 1);
	return true;
}

} // namespace SceneGraphMassTests::Bridge

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
