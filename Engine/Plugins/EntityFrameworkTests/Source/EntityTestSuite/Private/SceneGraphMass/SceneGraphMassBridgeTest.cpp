// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Entity.h"
#include "EntityMassHelper.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MassCommonFragments.h"
#include "MassEngineTypes.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "Misc/ScopeExit.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "SceneGraphMassTestTypes.h"
#include "SceneGraphTestFixtures.h"
#include "SceneTypes.h"
#include "Tests/AutomationCommon.h"
#include "TransformEntityComponent.h"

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

} // namespace SceneGraphMassTests::Bridge

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
