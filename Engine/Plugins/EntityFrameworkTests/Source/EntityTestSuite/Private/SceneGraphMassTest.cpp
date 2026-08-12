// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "ExecutionManager.h"
#include "HAL/IConsoleManager.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MassCommonFragments.h"
#include "MassEngineTypes.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "Mass/EntityView.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Misc/ScopeExit.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "SceneGraphMassTestTypes.h"
#include "SimulationEntity.h"
#include "SimulationEntitySubsystem.h"
#include "Tests/AutomationCommon.h"
#include "TransformEntityComponent.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass"

// Coverage for the SceneGraph to Mass bridge: entities created or mutated while Mass is processing (e.g., from actor tick code running in parallel with Mass processors)
// must use the deferred Mass API instead of the synchronous FMassEntityManager functions, which check IsProcessing() == false.
// The two ReproLegacyAssert scenarios reproduce the failure with SceneGraph.Mass.DeferWhileProcessing disabled
// (the legacy behavior, surfaced as an expected automation error instead of a crash); the rest validate the deferred behavior at its default.
// The TransformPublication scenarios cover the other deferral: marking an entity dirty and publishing its FTransformFragment are separate steps,
// with LegacyPathPublishesInline covering the SceneGraph.Mass.DeferTransformPublication rollback.
// The PendingDestroy scenario covers the teardown gating: element removals no-op between MarkMassEntityPendingDestroy and DestroyMassEntity.
// LateComponentAddBuildsEntity covers the reentrance gating: a contribution made while adding components to an in-scene entity must still build the Mass entity.
namespace SceneGraphMassTests
{

// Tests that create a UWorld must not be smoke tests: smoke tests can execute during engine pre-init, before UWorld::CreateWorld is safe to call.
constexpr EAutomationTestFlags WorldTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

/** Scoped override of a boolean console variable, restored on destruction. */
struct FScopedBoolCVar
{
	explicit FScopedBoolCVar(const TCHAR* InName, const bool bValue)
		: Variable(IConsoleManager::Get().FindConsoleVariable(InName))
	{
		// ensureAlways rather than ensure: these fire once per call site per process otherwise,
		// so after the first failure every later test would silently run against the ambient value instead of the path it means to pin.
		ensureAlwaysMsgf(Variable != nullptr, TEXT("Console variable '%s' does not exist; the scoped override would silently no-op"), InName);
		if (Variable)
		{
			bSavedValue = Variable->GetBool();
			Variable->Set(bValue, ECVF_SetByCode);

			// Set is ignored when the variable was last set at a higher priority (command line, ini, device profile).
			ensureAlwaysMsgf(Variable->GetBool() == bValue
				, TEXT("Console variable '%s' did not take the override; it is set at a higher priority"), InName);
		}
	}

	~FScopedBoolCVar()
	{
		if (Variable)
		{
			// Deliberately SetByCode, not the original priority:
			// the override above already raised the variable to SetByCode, so a lower-priority restore is rejected and the test value leaks into every later test.
			// The cost is that this variable stays at SetByCode for the rest of the process.
			Variable->Set(bSavedValue, ECVF_SetByCode);
		}
	}

	IConsoleVariable* Variable = nullptr;
	bool bSavedValue = false;
};

/**
 * Shared fixture: a minimal game world whose SceneGraph simulation entity and Mass entity manager mirror the runtime setup,
 * without loading a map (much lighter than the Verse Scene Graph smoke test map).
 */
struct FSceneGraphMassTestFixture
{
	/** Creates the test world and resolves the root simulation entity and Mass entity manager; returns false (and reports an error) on failure. */
	bool Initialize(FAutomationTestBase& Test)
	{
		if (!WorldWrapper.CreateTestWorld(EWorldType::Game))
		{
			Test.AddError(TEXT("Failed to create the test world"));
			return false;
		}

		UWorld* World = WorldWrapper.GetTestWorld();

		USimulationEntitySubsystem* SimulationSubsystem = World->GetSubsystem<USimulationEntitySubsystem>();
		ASimulationEntity* SimulationEntityActor = SimulationSubsystem ? SimulationSubsystem->GetOrCreateSimulationEntityActor() : nullptr;
		if (!SimulationEntityActor)
		{
			Test.AddError(TEXT("The test world has no simulation entity actor"));
			return false;
		}
		RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
		if (!RootEntity)
		{
			Test.AddError(TEXT("The test world has no root simulation entity"));
			return false;
		}

		UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
		if (!EntitySubsystem)
		{
			Test.AddError(TEXT("The test world has no Mass entity subsystem"));
			return false;
		}
		EntityManager = &EntitySubsystem->GetMutableEntityManager();
		return true;
	}

	/**
	 * Adds the initial FTransformFragment contribution to a detached entity.
	 * Needed again after every remove-from-parent: removing uninitializes the detached entity and resets its
	 * accumulated Mass state, mirroring how components re-contribute through OnInitializedInternal on re-add.
	 */
	void AddTransformContribution(TNotNull<verse::entity*> Child)
	{
		FTransformFragment TransformFragment;
		TransformFragment.SetTransform(InitialTransform);
		UE::SceneGraphAPI::Mass::AddInitializationFragment(Child, FConstStructView::Make(TransformFragment));
	}

	/**
	 * Creates a child entity with a Mass contribution (an initial FTransformFragment), detached from the scene.
	 * CreateEntityNative parents and scene-adds the new entity immediately, so the child is removed from its parent right away,
	 * mirroring the inventory flow (RemoveFromParentNative then AddEntitiesNative), and the contribution accumulates until the caller re-adds it to the scene.
	 */
	verse::entity* CreateContributingChild(FAutomationTestBase& Test)
	{
		verse::entity* Child = RootEntity->CreateEntityNative<verse::entity>();
		if (!Child || !Child->RemoveFromParentNative())
		{
			Test.AddError(TEXT("Failed to create a detached child entity"));
			return nullptr;
		}
		AddTransformContribution(Child);
		return Child;
	}

	/** Creates a contributing child and adds it to the scene outside any processing window, so its Mass entity is built synchronously. */
	verse::entity* CreateLiveChild(FAutomationTestBase& Test)
	{
		verse::entity* Child = CreateContributingChild(Test);
		if (!Child)
		{
			return nullptr;
		}
		if (!RootEntity->AddEntitiesNative({ Child }) || !UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid())
		{
			Test.AddError(TEXT("Failed to build the Mass entity on the synchronous path"));
			return nullptr;
		}
		return Child;
	}

	// Mass representation for SceneGraph entities is target-dependent; force it on for the test duration.
	FScopedBoolCVar EnableMassEntities{TEXT("SceneGraph.CreateMassEntity"), true};

	// FTestWorldWrapper destroys the world context before the world, so the simulation entity actor teardown would log "UWorld::DestroyActor: World has no context".
	// Skipping it is safe here: each test world lives in a uniquely named transient package,
	// so the deterministic actor name cannot clash before the world is garbage collected.
	FScopedBoolCVar SkipSimulationActorDestroyOnCleanup{TEXT("SceneGraph.DestroySimulationEntityActorOnWorldCleanup"), false};
	FTestWorldWrapper WorldWrapper;
	verse::simulation_entity* RootEntity = nullptr;
	FMassEntityManager* EntityManager = nullptr;
	const FTransform InitialTransform{FQuat::Identity, FVector(100.0, 200.0, 300.0)};
	const FTransform UpdatedTransform{FQuat::Identity, FVector(400.0, 500.0, 600.0)};
};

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
// A mark writes nothing by itself: the flush publishes the latest value per entity and signals once,
// so repeated marks between two flushes collapse to a single write and a single signal.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformBatchedFlushTest, TEST_NAME_ROOT ".TransformPublication.BatchedFlush", WorldTestFlags)
bool FSceneGraphMassTransformBatchedFlushTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	// Pin the batching path: the legacy rollback publishes inside MarkTransformDirty, which would invert every expectation below.
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	// Broadcasts and entities are counted separately: a regression to per-entity signalling keeps the entity total
	// but multiplies the broadcast count, which a single-entity test could not tell apart.
	int32 TransformBroadcastCount = 0;
	int32 TransformSignalCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle SignalHandle = SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).AddLambda(
		[&TransformBroadcastCount, &TransformSignalCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			++TransformBroadcastCount;
			TransformSignalCount += Entities.Num();
		});

	// The delegate captures the stack-local counter by reference and the subsystem outlives this scope: unbind on every return path.
	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).Remove(SignalHandle);
	};

	verse::entity* SecondChild = Fixture.CreateLiveChild(*this);
	if (!SecondChild)
	{
		return false;
	}

	const FTransform IntermediateTransform{FQuat::Identity, FVector(700.0, 800.0, 900.0)};
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, IntermediateTransform);
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);
	UE::SceneGraphAPI::Mass::MarkTransformDirty(SecondChild, Fixture.UpdatedTransform);

	const FTransformFragment* FragmentBeforeFlush = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present before the flush"), FragmentBeforeFlush);
	UTEST_TRUE(TEXT("Marking leaves the fragment untouched until the flush"), FragmentBeforeFlush->GetTransform().Equals(Fixture.InitialTransform));
	UTEST_EQUAL(TEXT("No TransformChanged signal is raised before the flush"), TransformSignalCount, 0);

	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the flush"), Fragment);
	UTEST_TRUE(TEXT("The flush publishes the latest marked transform, discarding the intermediate one"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));

	const FTransformFragment* SecondFragment = UE::SceneGraphAPI::Mass::GetEntityView(SecondChild).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The second entity has a transform fragment after the flush"), SecondFragment);
	UTEST_TRUE(TEXT("The flush publishes both entities"), SecondFragment->GetTransform().Equals(Fixture.UpdatedTransform));
	UTEST_EQUAL(TEXT("Repeated marks between two flushes coalesce, so each entity is signaled once"), TransformSignalCount, 2);
	UTEST_EQUAL(TEXT("Both entities are delivered in one batched broadcast per world"), TransformBroadcastCount, 1);

	// The flush must consume the queue: a second flush with nothing marked publishes nothing and signals nobody.
	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());
	UTEST_EQUAL(TEXT("A flush with no pending mark raises no broadcast"), TransformBroadcastCount, 1);
	return true;
}

//-----------------------------------------------------------------------------
// Destroying a marked entity must leave nothing behind that blocks the next incarnation from publishing.
// Removing from the parent also uninitializes, which resets the Mass state, so this does not cover a dirty flag leaking across the destroy.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformRepublishAfterRebuildTest, TEST_NAME_ROOT ".TransformPublication.RepublishesAfterRebuild", WorldTestFlags)
bool FSceneGraphMassTransformRepublishAfterRebuildTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	// The removal below defers a DestroyEntity command; flush it on every exit path rather than leaving it outstanding while the fixture tears the world down.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	// Mark, then take the entity out of the scene before the flush ever runs.
	// The destroy is deferred and no command flush happens here, so the Mass entity still exists; what the flush meets is an entry whose owning state was reset.
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);
	UTEST_TRUE(TEXT("Removing a marked entity from the scene succeeds"), Child->RemoveFromParentNative());

	// Drains the stale entry; the sibling RepublishesAfterMassRebuild test asserts the no-write behavior with a broadcast counter.
	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());

	Fixture.AddTransformContribution(Child);
	UTEST_TRUE(TEXT("Re-adding the entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	UTEST_TRUE(TEXT("The rebuilt entity has a valid Mass entity"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	const FTransform RebuiltTransform{FQuat::Identity, FVector(1100.0, 1200.0, 1300.0)};
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, RebuiltTransform);
	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The rebuilt entity has a transform fragment"), Fragment);
	UTEST_TRUE(TEXT("The rebuilt entity publishes transforms again"), Fragment->GetTransform().Equals(RebuiltTransform));
	return true;
}

//-----------------------------------------------------------------------------
// Destroying the Mass entity leaves the aggregator state alive, and EnsureMassEntityCreated builds a new one from it.
// The dirty flag must not survive that transition: the flush skips a stale entry without clearing it, so a leaked flag blocks every later re-queue.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformRepublishAfterMassRebuildTest, TEST_NAME_ROOT ".TransformPublication.RepublishesAfterMassRebuild", WorldTestFlags)
bool FSceneGraphMassTransformRepublishAfterMassRebuildTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	// The destroy below defers a Mass command; flush it on every exit path.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);

	UE::SceneGraphAPI::Mass::DestroyMassEntity(Child);
	UTEST_FALSE(TEXT("The entity view no longer resolves after the destroy"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	// The destroy is deferred; run it now so the rebuild below does not leave it outstanding against a second Mass entity.
	Fixture.EntityManager->FlushCommands();
	UTEST_TRUE(TEXT("The aggregator state outlives the Mass entity"), UE::SceneGraphAPI::Mass::HasMassState(Child));

	// Flushing between the destroy and the rebuild drops the entry queued against the dead handle.
	int32 StaleBroadcastCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle StaleSignalHandle = SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).AddLambda(
		[&StaleBroadcastCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			++StaleBroadcastCount;
		});
	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).Remove(StaleSignalHandle);
	};

	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());
	UTEST_EQUAL(TEXT("The stale entry publishes nothing and signals nobody"), StaleBroadcastCount, 0);

	UE::SceneGraphAPI::Mass::EnsureMassEntityCreated(Child);
	UTEST_TRUE(TEXT("A new Mass entity is built from the surviving state"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	const FTransform RebuiltTransform{FQuat::Identity, FVector(1400.0, 1500.0, 1600.0)};
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, RebuiltTransform);
	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The rebuilt Mass entity has a transform fragment"), Fragment);
	UTEST_TRUE(TEXT("The rebuilt Mass entity publishes transforms again"), Fragment->GetTransform().Equals(RebuiltTransform));
	return true;
}

//-----------------------------------------------------------------------------
// The rollback path publishes inline instead of queueing, so the fragment and the signal land without any flush.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformLegacyPathTest, TEST_NAME_ROOT ".TransformPublication.LegacyPathPublishesInline", WorldTestFlags)
bool FSceneGraphMassTransformLegacyPathTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar DisableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), false};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	int32 TransformBroadcastCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle SignalHandle = SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).AddLambda(
		[&TransformBroadcastCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			++TransformBroadcastCount;
		});

	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).Remove(SignalHandle);
	};

	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present"), Fragment);
	UTEST_TRUE(TEXT("The legacy path writes the fragment without waiting for a flush"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));
	UTEST_EQUAL(TEXT("The legacy path signals per mark, inline"), TransformBroadcastCount, 1);
	return true;
}

//-----------------------------------------------------------------------------
// The production wiring: marks queue for the world's publication node (registered in the PrePhysics execution phase at world initialization),
// which the world tick runs; the manager's Execute pass alone must not publish.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformFlushesFromWorldPhaseTest, TEST_NAME_ROOT ".TransformPublication.FlushesFromWorldPhase", WorldTestFlags)
bool FSceneGraphMassTransformFlushesFromWorldPhaseTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);

	const FTransformFragment* FragmentBeforeExecute = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present before the execute"), FragmentBeforeExecute);
	UTEST_TRUE(TEXT("Marking leaves the fragment untouched until the flush"), FragmentBeforeExecute->GetTransform().Equals(Fixture.InitialTransform));

	// Finishes registering the publication node created at world initialization, and pins the wiring:
	// the manager's Execute pass alone must not publish - publication belongs to the world's phase.
	FExecutionManager::Get().Execute();

	const FTransformFragment* FragmentAfterExecute = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the execute"), FragmentAfterExecute);
	UTEST_TRUE(TEXT("The Execute pass alone no longer publishes"), FragmentAfterExecute->GetTransform().Equals(Fixture.InitialTransform));

	// The world tick runs the TG_PrePhysics tick function that continues the PrePhysics execution phase, which runs the publication node.
	UTEST_TRUE(TEXT("The test world ticks"), Fixture.WorldWrapper.TickTestWorld());

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the world tick"), Fragment);
	UTEST_TRUE(TEXT("The world's PrePhysics phase publishes the pending transform"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));

	// Steady state: a later mark must republish on a later phase pass with no re-arming in between -
	// the publication node is unconditional precisely because a signaled node consumed its one signal and never ran again.
	const FTransform SecondTransform{FQuat::Identity, FVector(700.0, 800.0, 900.0)};
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, SecondTransform);
	// Production runs Execute (OnBeginFrame) before every world tick; doing the same here also recovers the phase graph if the previous tick left it suspended mid-chain.
	FExecutionManager::Get().Execute();
	// FTickTaskManager only re-queues tick functions once GFrameCounter advances, and TickTestWorld only increments it after BeginPlay - advance manually.
	// Not restored: rolling the monotonic counter back would make already-visited tick functions skip a frame.
	GFrameCounter++;
	UTEST_TRUE(TEXT("The test world ticks a second frame"), Fixture.WorldWrapper.TickTestWorld());

	const FTransformFragment* SecondFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the second world tick"), SecondFragment);
	UTEST_TRUE(TEXT("A second mark republishes on a later phase pass"), SecondFragment->GetTransform().Equals(SecondTransform));
	return true;
}

//-----------------------------------------------------------------------------
// A mark on a reserved-but-unbuilt entity cannot be queued, so it must reach the pending composition instead:
// initialization values are add-if-absent, so dropping it would publish the transform captured at initialization indefinitely.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformMarkDuringPendingBuildTest, TEST_NAME_ROOT ".TransformPublication.MarkDuringPendingBuild", WorldTestFlags)
bool FSceneGraphMassTransformMarkDuringPendingBuildTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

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
		UTEST_FALSE(TEXT("The entity view is invalid while the build is pending"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

		UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);
	}
	Fixture.EntityManager->FlushCommands();

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The Mass entity is built at the command flush"), View.IsValid());
	const FTransformFragment* Fragment = View.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the deferred build"), Fragment);
	UTEST_TRUE(TEXT("The deferred build publishes the transform marked while it was pending, not the one captured at initialization")
		, Fragment->GetTransform().Equals(Fixture.UpdatedTransform));
	return true;
}

//-----------------------------------------------------------------------------
// The publication node's IsProcessing skip:
// a phase pass that overlaps Mass processing leaves the entries queued instead of racing the processors, and the next pass outside processing drains them.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformDefersWhileProcessingTest, TEST_NAME_ROOT ".TransformPublication.DefersWhileMassProcessing", WorldTestFlags)
bool FSceneGraphMassTransformDefersWhileProcessingTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);
	FExecutionManager::Get().Execute();

	// UTEST_* inside the scope below returns early from RunTest on failure,
	// which would skip the flush and leave deferred commands outstanding while the fixture tears the world down; runs before the fixture is destroyed.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	{
		// Holds IsProcessing across the world tick, so the publication node's pass overlaps Mass processing.
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		GFrameCounter++;
		UTEST_TRUE(TEXT("The test world ticks while Mass is processing"), Fixture.WorldWrapper.TickTestWorld());

		const FTransformFragment* FragmentDuring = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
		UTEST_NOT_NULL(TEXT("The transform fragment is present during processing"), FragmentDuring);
		UTEST_TRUE(TEXT("The publication node skips while Mass is processing"), FragmentDuring->GetTransform().Equals(Fixture.InitialTransform));
	}

	// The entries stayed queued; the next pass outside processing publishes them.
	GFrameCounter++;
	UTEST_TRUE(TEXT("The test world ticks outside processing"), Fixture.WorldWrapper.TickTestWorld());

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the drain"), Fragment);
	UTEST_TRUE(TEXT("The queued transform publishes on the next pass outside processing"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));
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

} // SceneGraphMassTests

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
