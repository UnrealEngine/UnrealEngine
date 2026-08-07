// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassDeferredCreationTestTypes.h"
#include "EntityMassHelper.h"
#include "HAL/IConsoleManager.h"
#include "Mass/TestableEnsures.h"
#include "MassCommonFragments.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "Mass/EntityView.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Misc/ScopeExit.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "SimulationEntity.h"
#include "SimulationEntitySubsystem.h"
#include "Tests/AutomationCommon.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass"

// Coverage for FORT-1132703: SceneGraph entities created or mutated while Mass is processing (e.g., from actor tick code running in parallel with Mass processors)
// must use the deferred Mass API instead of the synchronous FMassEntityManager functions, which check IsProcessing() == false.
// Each scenario reproduces the failure with SceneGraph.Mass.DeferWhileProcessing disabled
// (the legacy behavior, surfaced as a testable-ensure error instead of a crash) and validates the deferred behavior with it enabled.
namespace EntityMassDeferredTests
{

// Tests that create a UWorld must not be smoke tests: smoke tests can execute during engine pre-init, before UWorld::CreateWorld is safe to call.
constexpr EAutomationTestFlags WorldTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

/** Scoped override of a boolean console variable, restored on destruction. */
struct FScopedBoolCVar
{
	explicit FScopedBoolCVar(const TCHAR* InName, const bool bValue)
		: Variable(IConsoleManager::Get().FindConsoleVariable(InName))
	{
		if (Variable)
		{
			bSavedValue = Variable->GetBool();
			Variable->Set(bValue, ECVF_SetByCode);
		}
	}

	~FScopedBoolCVar()
	{
		if (Variable)
		{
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
// Use case 1 repro (FORT-1132703): with the deferral rolled back,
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
		Fixture.RootEntity->AddEntitiesNative({ Child });
	}
	Fixture.EntityManager->FlushCommands();

	UTEST_FALSE(TEXT("No Mass entity is built on the legacy path"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	return true;
}

//-----------------------------------------------------------------------------
// Use case 1 fix: adding an entity to the scene during Mass processing defers the build to the command flush.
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
// Use case 2 repro: with the deferral rolled back, mutating a live entity during Mass processing calls the synchronous AddTagToEntity and trips the sync-API check.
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
// Use case 2 fix: mutations on a live entity during Mass processing are routed through deferred commands and applied at the flush,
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

} // EntityMassDeferredTests

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
