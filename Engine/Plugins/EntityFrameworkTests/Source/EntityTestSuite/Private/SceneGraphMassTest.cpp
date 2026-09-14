// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "ExecutionManager.h"
#include "HAL/IConsoleManager.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/Executor.h"
#include "Mass/ProcessingContext.h"
#include "Mass/TestableEnsures.h"
#include "MassCommonFragments.h"
#include "MassEngineTypes.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "Mass/EntityView.h"
#include "MassSignalSubsystem.h"
#include "Materials/Material.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeExit.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphMassTestTypes.h"
#include "SceneTypes.h"
#include "SimulationEntity.h"
#include "SimulationEntitySubsystem.h"
#include "Templates/UnrealTemplate.h"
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
// The BatchCreation scenarios cover the grouped builds collected by FScopedEntityCreationBatch, with RollbackRestoresPerEntityBuilds covering the SceneGraph.Mass.BatchEntityCreation rollback.
// The CustomPrimitiveData scenarios cover the bridge from the mesh_component store to FMassCustomPrimitiveDataFragment on a live entity, and the ISM opt-out a non-empty store drives.
// The ISMBatching scenarios cover the material usage-flag opt-out the auto-ISM batching processor applies, its rollback CVar,
// and the re-key of a batched instance whose visual properties or determinant sign no longer match the group it was batched into.
// The Visibility scenario covers a visibility flip after entity creation: an invisible mesh leaves ISM batching and a visible one re-enters it.
namespace SceneGraphMassTests
{

// Tests that create a UWorld must not be smoke tests: smoke tests can execute during engine pre-init, before UWorld::CreateWorld is safe to call.
constexpr EAutomationTestFlags WorldTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

/** Prebuilt engine asset, resolving to a real UStaticMesh so a mesh_component picks the static mesh implementation. */
static const TCHAR* MeshAssetPath = TEXT("/Engine/BasicShapes/Cube.Cube");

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

	/**
	 * Creates a detached child carrying a transform component and a mesh_component bound to the engine cube.
	 * A detached entity is uninitialized, so its components only initialize when the caller adds it to the scene:
	 * everything staged on the component until then is visible to the implementation, which is the window the
	 * custom primitive data flow depends on.
	 * Returns nullptr, after reporting, when the child, the component, or the mesh asset could not be set up.
	 */
	verse::mesh_component* CreateDetachedMeshChild(FAutomationTestBase& Test, verse::entity*& OutChild)
	{
		OutChild = RootEntity->CreateEntityNative<verse::entity>();
		if (!OutChild || !OutChild->RemoveFromParentNative())
		{
			Test.AddError(TEXT("Failed to create a detached child entity"));
			return nullptr;
		}

		// The mesh implementation creates a transform component when the entity has none; add it up front, as the runtime flow does.
		OutChild->GetOrCreateComponentByType<verse::transform_component>();

		verse::mesh_component* MeshComponent = OutChild->GetOrCreateComponentByType<verse::mesh_component>();
		if (!MeshComponent)
		{
			Test.AddError(TEXT("Failed to add a mesh component to the detached child"));
			return nullptr;
		}

		verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
		MeshAsset->SetAssetPath(MeshAssetPath);
		MeshComponent->Mesh.Init(MeshAsset, MeshComponent);

		// The implementation factory is keyed on the asset class: only an asset resolving to a UStaticMesh selects one.
		if (!Cast<UStaticMesh>(MeshComponent->GetUEAsset()))
		{
			Test.AddError(FString::Printf(TEXT("Failed to resolve '%s' as a static mesh"), MeshAssetPath));
			return nullptr;
		}
		return MeshComponent;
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
// Under mass.FullyParallel the Mass processing window overlaps every publication pass, so an overlapped flush cannot wait for a non-processing pass:
// it consumes the queue into a deferred command that lands at the manager's own command flush.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformFlushDuringProcessingTest, TEST_NAME_ROOT ".TransformPublication.FlushDuringProcessingDefers", WorldTestFlags)
bool FSceneGraphMassTransformFlushDuringProcessingTest::RunTest(const FString& Parameters)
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

	int32 TransformSignalCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle SignalHandle = SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).AddLambda(
		[&TransformSignalCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			TransformSignalCount += Entities.Num();
		});

	// The delegate captures the stack-local counter by reference and the subsystem outlives this scope: unbind on every return path.
	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).Remove(SignalHandle);
	};

	// UTEST_* inside the scope below returns early on failure, which would leave the deferred publication outstanding while the fixture tears the world down.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);
	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());

		const FTransformFragment* PendingFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
		UTEST_NOT_NULL(TEXT("The transform fragment is present"), PendingFragment);
		UTEST_TRUE(TEXT("The overlapped flush defers the write instead of racing the processors"), PendingFragment->GetTransform().Equals(Fixture.InitialTransform));
		UTEST_EQUAL(TEXT("No signal is raised while the write is deferred"), TransformSignalCount, 0);
	}
	Fixture.EntityManager->FlushCommands();

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the command flush"), Fragment);
	UTEST_TRUE(TEXT("The deferred publication lands at the command flush"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));
	UTEST_EQUAL(TEXT("The entity is signaled once by the deferred publication"), TransformSignalCount, 1);

	// The overlapped flush must still consume the queue: a later non-overlapped flush finds nothing to republish.
	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());
	UTEST_EQUAL(TEXT("The queue was consumed by the overlapped flush"), TransformSignalCount, 1);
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
// The publication node's overlap handling, driven through a real world tick:
// a pass that overlaps Mass processing consumes the queue into a deferred command landing at the manager's command flush, instead of racing the processors with direct writes.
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
		UTEST_TRUE(TEXT("The overlapped pass leaves the fragment for the command flush instead of racing the processors"), FragmentDuring->GetTransform().Equals(Fixture.InitialTransform));
	}

	// The overlapped pass consumed the queue into a deferred command; the manager's command flush lands the publication.
	Fixture.EntityManager->FlushCommands();

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the command flush"), Fragment);
	UTEST_TRUE(TEXT("The publication deferred by the overlapped pass lands at the command flush"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));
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

//-----------------------------------------------------------------------------
// Batched creation: siblings added in one call share one grouped build, so the creation observers broadcast one entity collection instead of one per entity,
// and every entity still comes out fully initialized by the time the add returns.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationGroupingTest, TEST_NAME_ROOT ".BatchCreation.GroupsSiblingsIntoOneObserverPass", WorldTestFlags)
bool FSceneGraphMassBatchCreationGroupingTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	// Pin the batching path: an ambient rollback value would invert every grouped expectation below.
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[3] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1] || !Children[2])
	{
		return false;
	}

	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1], Children[2] }));

	UTEST_EQUAL(TEXT("One batched creation broadcast covers all same-composition siblings"), Counter->ExecutionCount, 1);
	UTEST_EQUAL(TEXT("The broadcast observed every sibling"), Counter->ObservedEntityCount, 3);

	for (verse::entity* Child : Children)
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("Every sibling's Mass entity is built when the add returns"), View.IsValid());
		const FTransformFragment* Fragment = View.GetFragmentDataPtr<FTransformFragment>();
		UTEST_NOT_NULL(TEXT("Every sibling carries its initial transform fragment"), Fragment);
		UTEST_TRUE(TEXT("Every sibling's initial transform value is applied"), Fragment->GetTransform().Equals(Fixture.InitialTransform));
	}
	return true;
}

//-----------------------------------------------------------------------------
// Batched creation groups by shared fragment VALUES, not just composition: chunk selection takes one value set per batched call,
// so same-composition entities with different const shared values must split into separate grouped builds and still land their own values.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationSharedValueSplitTest, TEST_NAME_ROOT ".BatchCreation.SplitsByConstSharedValues", WorldTestFlags)
bool FSceneGraphMassBatchCreationSharedValueSplitTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[3] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1] || !Children[2])
	{
		return false;
	}

	// First two children share a collision settings value, the third differs.
	FMassPhysicsCollisionSettingsFragment SharedSettings;
	SharedSettings.CollisionType = ECollisionEnabled::QueryOnly;
	UTEST_TRUE(TEXT("Queueing the shared value on the first child succeeds")
		, UE::SceneGraphAPI::Mass::AddConstFragmentToShare(Children[0], FInstancedStruct::Make(SharedSettings)));
	UTEST_TRUE(TEXT("Queueing the shared value on the second child succeeds")
		, UE::SceneGraphAPI::Mass::AddConstFragmentToShare(Children[1], FInstancedStruct::Make(SharedSettings)));

	FMassPhysicsCollisionSettingsFragment DivergentSettings;
	DivergentSettings.CollisionType = ECollisionEnabled::QueryAndPhysics;
	UTEST_TRUE(TEXT("Queueing the divergent value on the third child succeeds")
		, UE::SceneGraphAPI::Mass::AddConstFragmentToShare(Children[2], FInstancedStruct::Make(DivergentSettings)));

	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1], Children[2] }));

	UTEST_EQUAL(TEXT("The batch splits into one grouped build per shared value"), Counter->ExecutionCount, 2);
	UTEST_EQUAL(TEXT("The two broadcasts observed every sibling"), Counter->ObservedEntityCount, 3);

	const ECollisionEnabled::Type ExpectedTypes[3] = {ECollisionEnabled::QueryOnly, ECollisionEnabled::QueryOnly, ECollisionEnabled::QueryAndPhysics};
	for (int32 ChildIndex = 0; ChildIndex < 3; ++ChildIndex)
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Children[ChildIndex]);
		UTEST_TRUE(TEXT("Every sibling's Mass entity is built when the add returns"), View.IsValid());
		const FMassPhysicsCollisionSettingsFragment* Settings = View.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
		UTEST_NOT_NULL(TEXT("Every sibling carries its collision settings const shared fragment"), Settings);
		UTEST_EQUAL(TEXT("Every sibling landed its own shared value"), Settings->CollisionType.GetValue(), ExpectedTypes[ChildIndex]);
	}
	return true;
}

//-----------------------------------------------------------------------------
// A queued creation destroyed before the flush must not leak its reserved handle: the flush detects the disowned entry and releases the reservation itself.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationCanceledTest, TEST_NAME_ROOT ".BatchCreation.DestroyBeforeFlushReleasesReservation", WorldTestFlags)
bool FSceneGraphMassBatchCreationCanceledTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// The primed live entity keeps the baseline meaningful: DebugGetEntityCount reads -1 on untouched storage.
	if (!Fixture.CreateLiveChild(*this))
	{
		return false;
	}

	verse::entity* Child = Fixture.CreateContributingChild(*this);
	if (!Child)
	{
		return false;
	}

#if WITH_MASSENTITY_DEBUG
	const int32 BaselineEntityCount = Fixture.EntityManager->DebugGetEntityCount();
#endif // WITH_MASSENTITY_DEBUG

	// UTEST_* inside the scope below returns early from RunTest on failure:
	// flush whatever the early return leaves deferred before the fixture tears the world down.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	{
		UE::SceneGraphAPI::Mass::FScopedEntityCreationBatch OuterBatch;

		UTEST_TRUE(TEXT("Adding the entity inside an outer batch scope succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
		UTEST_FALSE(TEXT("The entity view is invalid while the batched build is queued"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

		UTEST_TRUE(TEXT("Removing the entity before the flush succeeds"), Child->RemoveFromParentNative());
	}

	Fixture.EntityManager->FlushCommands();

	UTEST_FALSE(TEXT("No Mass entity exists after the canceled batched build"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
#if WITH_MASSENTITY_DEBUG
	UTEST_EQUAL(TEXT("The reserved handle was released (no leaked entity)"), Fixture.EntityManager->DebugGetEntityCount(), BaselineEntityCount);
#endif // WITH_MASSENTITY_DEBUG
	return true;
}

//-----------------------------------------------------------------------------
// A batch flushed while Mass is processing defers as one create command carrying the whole batch, and the command flush still builds it grouped.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDuringProcessingTest, TEST_NAME_ROOT ".BatchCreation.DuringProcessingDefersWholeBatch", WorldTestFlags)
bool FSceneGraphMassBatchCreationDuringProcessingTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	const FScopedBoolCVar EnableDeferral{TEXT("SceneGraph.Mass.DeferWhileProcessing"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[2] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1])
	{
		return false;
	}

	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	// UTEST_* inside the scope below returns early from RunTest on failure,
	// which would skip the flush and leave the deferred batch create outstanding while the fixture tears the world down; runs before the fixture is destroyed.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();

		UTEST_TRUE(TEXT("Adding entities during Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1] }));
		UTEST_FALSE(TEXT("The first entity view is invalid while the batch is deferred"), UE::SceneGraphAPI::Mass::GetEntityView(Children[0]).IsValid());
		UTEST_FALSE(TEXT("The second entity view is invalid while the batch is deferred"), UE::SceneGraphAPI::Mass::GetEntityView(Children[1]).IsValid());
	}

	Fixture.EntityManager->FlushCommands();

	UTEST_EQUAL(TEXT("The command flush built the whole batch through one grouped broadcast"), Counter->ExecutionCount, 1);
	UTEST_EQUAL(TEXT("The broadcast observed both entities"), Counter->ObservedEntityCount, 2);

	for (verse::entity* Child : Children)
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("Every entity is built at the command flush"), View.IsValid());
		const FTransformFragment* Fragment = View.GetFragmentDataPtr<FTransformFragment>();
		UTEST_NOT_NULL(TEXT("Every entity carries its initial transform fragment"), Fragment);
		UTEST_TRUE(TEXT("Every entity's initial transform value is applied"), Fragment->GetTransform().Equals(Fixture.InitialTransform));
	}
	return true;
}

//-----------------------------------------------------------------------------
// Rollback: with SceneGraph.Mass.BatchEntityCreation off, the legacy per-entity builds are restored -
// one creation broadcast per entity, still fully initialized when the add returns.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationRollbackTest, TEST_NAME_ROOT ".BatchCreation.RollbackRestoresPerEntityBuilds", WorldTestFlags)
bool FSceneGraphMassBatchCreationRollbackTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar DisableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), false};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[3] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1] || !Children[2])
	{
		return false;
	}

	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1], Children[2] }));

	UTEST_EQUAL(TEXT("The legacy path broadcasts once per entity"), Counter->ExecutionCount, 3);
	UTEST_EQUAL(TEXT("The broadcasts observed every sibling"), Counter->ObservedEntityCount, 3);

	for (verse::entity* Child : Children)
	{
		UTEST_TRUE(TEXT("Every sibling's Mass entity is built when the add returns"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	}
	return true;
}

//-----------------------------------------------------------------------------
// A creation observer contributing to a SIBLING of the same batched group hits the mutation window:
// the sibling's aggregator still reads BuildPending while its Mass entity is already built,
// so the contributions must land on the built entity through the finalize reconcile instead of being lost
// (fragment adds used to trip the archetype's FindChecked; const-shared adds used to strand silently).
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationSiblingMutationTest, TEST_NAME_ROOT ".BatchCreation.SiblingMutationReconciles", WorldTestFlags)
bool FSceneGraphMassBatchCreationSiblingMutationTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[2] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1])
	{
		return false;
	}

	UEntityMassSiblingMutationTestProcessor* Mutator = NewObject<UEntityMassSiblingMutationTestProcessor>();
	Mutator->SiblingToMutate = Children[1];
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Mutator);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Mutator);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1] }));

	const FMassEntityView MutatedView = UE::SceneGraphAPI::Mass::GetEntityView(Children[1]);
	UTEST_TRUE(TEXT("The mutated sibling's Mass entity is built when the add returns"), MutatedView.IsValid());
	const FEntityMassSiblingMutationTestFragment* TestFragment = MutatedView.GetFragmentDataPtr<FEntityMassSiblingMutationTestFragment>();
	UTEST_NOT_NULL(TEXT("The fragment contributed by the observer landed on the built entity"), TestFragment);
	UTEST_EQUAL(TEXT("The contributed fragment carries the observer's value"), TestFragment->Value, 42);
	UTEST_TRUE(TEXT("The tag contributed by the observer landed"), MutatedView.HasTag<FMassRenderISMCandidateTag>());
	const FMassPhysicsCollisionSettingsFragment* Settings = MutatedView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
	UTEST_NOT_NULL(TEXT("The const shared fragment contributed by the observer landed"), Settings);
	UTEST_EQUAL(TEXT("The const shared fragment carries the observer's value"), Settings->CollisionType.GetValue(), ECollisionEnabled::QueryOnly);
	const FTransformFragment* MutatedTransform = MutatedView.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The mutated sibling still carries its initial transform fragment"), MutatedTransform);
	UTEST_TRUE(TEXT("The mutated sibling's initial transform value is applied"), MutatedTransform->GetTransform().Equals(Fixture.InitialTransform));

	const FMassEntityView UntouchedView = UE::SceneGraphAPI::Mass::GetEntityView(Children[0]);
	UTEST_TRUE(TEXT("The untouched sibling's Mass entity is built"), UntouchedView.IsValid());
	UTEST_NULL(TEXT("The untouched sibling did not receive the observer's fragment"), UntouchedView.GetFragmentDataPtr<FEntityMassSiblingMutationTestFragment>());
	return true;
}

//-----------------------------------------------------------------------------
// A parent and its owned child added in one scene-add operation share a composition, so they land in ONE grouped create.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationParentChildTest, TEST_NAME_ROOT ".BatchCreation.ParentChildShareOneGroup", WorldTestFlags)
bool FSceneGraphMassBatchCreationParentChildTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Parent = Fixture.CreateContributingChild(*this);
	if (!Parent)
	{
		return false;
	}
	verse::entity* Child = Parent->CreateEntityNative<verse::entity>();
	UTEST_NOT_NULL(TEXT("Creating a child under the detached parent succeeds"), Child);
	Fixture.AddTransformContribution(Child);

	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the parent subtree outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Parent }));

	UTEST_TRUE(TEXT("The parent's Mass entity is built when the add returns"), UE::SceneGraphAPI::Mass::GetEntityView(Parent).IsValid());
	UTEST_TRUE(TEXT("The child's Mass entity is built when the add returns"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	UTEST_EQUAL(TEXT("Parent and child were created through one grouped broadcast"), Counter->ExecutionCount, 1);
	UTEST_EQUAL(TEXT("The grouped broadcast covered both entities"), Counter->ObservedEntityCount, 2);
	return true;
}

//-----------------------------------------------------------------------------
// A creation observer destroying group members from inside the creation broadcast exercises the
// destroyed-before-the-batched-call-returns window: the creation notification's context flushes the deferred
// destroys inside the batched create, so the finalize loop sees invalid handles and must consume the members
// without asserting or leaking reservations.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDestroyMidCreateTest, TEST_NAME_ROOT ".BatchCreation.ObserverDestroysMembersMidCreate", WorldTestFlags)
bool FSceneGraphMassBatchCreationDestroyMidCreateTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// The primed live entity keeps the baseline meaningful: DebugGetEntityCount reads -1 on untouched storage.
	if (!Fixture.CreateLiveChild(*this))
	{
		return false;
	}
#if WITH_MASSENTITY_DEBUG
	const int32 BaselineEntityCount = Fixture.EntityManager->DebugGetEntityCount();
#endif // WITH_MASSENTITY_DEBUG

	verse::entity* Children[2] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1])
	{
		return false;
	}

	// UTEST_* inside the scope below returns early from RunTest on failure:
	// flush whatever the early return leaves deferred before the fixture tears the world down.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	UEntityMassDestroyObservedTestProcessor* Destroyer = NewObject<UEntityMassDestroyObservedTestProcessor>();
	Destroyer->bArmed = true;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Destroyer);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Destroyer);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1] }));

	UTEST_FALSE(TEXT("The first member's Mass entity is gone"), UE::SceneGraphAPI::Mass::GetEntityView(Children[0]).IsValid());
	UTEST_FALSE(TEXT("The second member's Mass entity is gone"), UE::SceneGraphAPI::Mass::GetEntityView(Children[1]).IsValid());
#if WITH_MASSENTITY_DEBUG
	UTEST_EQUAL(TEXT("The destroyed members leaked no entity or reservation"), Fixture.EntityManager->DebugGetEntityCount(), BaselineEntityCount);
#endif // WITH_MASSENTITY_DEBUG
	return true;
}

//-----------------------------------------------------------------------------
// An earlier group's creation observer contributing to a LATER group's member drifts that member's pending
// state from its group snapshot: the pre-build recheck detects it and the member rebuilds individually through
// the drifted-indices path, with the mutation (including a const-shared swap over its base value) applied.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDriftRebuildTest, TEST_NAME_ROOT ".BatchCreation.ObserverDriftsLaterGroupMember", WorldTestFlags)
bool FSceneGraphMassBatchCreationDriftRebuildTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// B carries a const-shared base value A lacks, so A and B land in different groups and A's group builds first.
	verse::entity* EntityA = Fixture.CreateContributingChild(*this);
	verse::entity* EntityB = Fixture.CreateContributingChild(*this);
	if (!EntityA || !EntityB)
	{
		return false;
	}
	FMassPhysicsCollisionSettingsFragment BaseCollision;
	BaseCollision.CollisionType = ECollisionEnabled::NoCollision;
	UTEST_TRUE(TEXT("Contributing the base const shared value succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityB, FInstancedStruct::Make(BaseCollision)));

	UEntityMassSiblingMutationTestProcessor* Mutator = NewObject<UEntityMassSiblingMutationTestProcessor>();
	Mutator->SiblingToMutate = EntityB;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Mutator);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Mutator);
	};
	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding both entities outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ EntityA, EntityB }));

	UTEST_EQUAL(TEXT("Both members were created through separate broadcasts"), Counter->ExecutionCount, 2);
	UTEST_EQUAL(TEXT("Both entities were created"), Counter->ObservedEntityCount, 2);

	const FMassEntityView DriftedView = UE::SceneGraphAPI::Mass::GetEntityView(EntityB);
	UTEST_TRUE(TEXT("The drifted member's Mass entity is built"), DriftedView.IsValid());
	const FEntityMassSiblingMutationTestFragment* TestFragment = DriftedView.GetFragmentDataPtr<FEntityMassSiblingMutationTestFragment>();
	UTEST_NOT_NULL(TEXT("The mid-broadcast fragment contribution landed on the drifted member"), TestFragment);
	UTEST_EQUAL(TEXT("The contributed fragment carries the observer's value"), TestFragment->Value, 42);
	const FMassPhysicsCollisionSettingsFragment* Settings = DriftedView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
	UTEST_NOT_NULL(TEXT("The drifted member carries the const shared type"), Settings);
	UTEST_EQUAL(TEXT("The observer's const shared value replaced the base value (latest wins)"), Settings->CollisionType.GetValue(), ECollisionEnabled::QueryOnly);
	return true;
}

//-----------------------------------------------------------------------------
// Drifted members that still share (composition, shared values) rebuild GROUPED, not serially:
// an earlier group's creation observers drift two later members identically, and the drifted set builds through one broadcast.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDriftRegroupTest, TEST_NAME_ROOT ".BatchCreation.DriftedSetRebuildsGrouped", WorldTestFlags)
bool FSceneGraphMassBatchCreationDriftRegroupTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// B and C carry the same const-shared base value A lacks: they share a later group and A's group builds first.
	verse::entity* EntityA = Fixture.CreateContributingChild(*this);
	verse::entity* EntityB = Fixture.CreateContributingChild(*this);
	verse::entity* EntityC = Fixture.CreateContributingChild(*this);
	if (!EntityA || !EntityB || !EntityC)
	{
		return false;
	}
	FMassPhysicsCollisionSettingsFragment BaseCollision;
	BaseCollision.CollisionType = ECollisionEnabled::NoCollision;
	UTEST_TRUE(TEXT("Contributing the base const shared value to the second member succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityB, FInstancedStruct::Make(BaseCollision)));
	UTEST_TRUE(TEXT("Contributing the base const shared value to the third member succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityC, FInstancedStruct::Make(BaseCollision)));

	// One one-shot mutator per target: both fire during A's build and drift B and C identically.
	UEntityMassSiblingMutationTestProcessor* MutatorB = NewObject<UEntityMassSiblingMutationTestProcessor>();
	MutatorB->SiblingToMutate = EntityB;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(MutatorB);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(MutatorB);
	};
	UEntityMassSiblingMutationTestProcessor* MutatorC = NewObject<UEntityMassSiblingMutationTestProcessor>();
	MutatorC->SiblingToMutate = EntityC;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(MutatorC);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(MutatorC);
	};
	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the three entities outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ EntityA, EntityB, EntityC }));

	UTEST_EQUAL(TEXT("The identically drifted members rebuilt through one broadcast: the first group, then the re-grouped drifted set"), Counter->ExecutionCount, 2);
	UTEST_EQUAL(TEXT("All three entities were created"), Counter->ObservedEntityCount, 3);
	for (verse::entity* Drifted : { EntityB, EntityC })
	{
		const FMassEntityView DriftedView = UE::SceneGraphAPI::Mass::GetEntityView(Drifted);
		UTEST_TRUE(TEXT("The drifted member's Mass entity is built"), DriftedView.IsValid());
		const FEntityMassSiblingMutationTestFragment* TestFragment = DriftedView.GetFragmentDataPtr<FEntityMassSiblingMutationTestFragment>();
		UTEST_NOT_NULL(TEXT("The mid-broadcast fragment contribution landed on the drifted member"), TestFragment);
		UTEST_EQUAL(TEXT("The contributed fragment carries the observer's value"), TestFragment->Value, 42);
		const FMassPhysicsCollisionSettingsFragment* Settings = DriftedView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
		UTEST_NOT_NULL(TEXT("The drifted member carries the const shared type"), Settings);
		UTEST_EQUAL(TEXT("The observer's const shared value replaced the base value"), Settings->CollisionType.GetValue(), ECollisionEnabled::QueryOnly);
	}
	return true;
}

//-----------------------------------------------------------------------------
// A drifted rebuild's own observers can drift ANOTHER pending member, so drifted rebuilds cascade:
// A's build drifts B and C, B's rebuild strips C's interned const-shared type, and C still converges to a build without the stripped type.
// Exercises a third re-group round and the cross-round re-resolve + re-intern of pending state.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDriftCascadeTest, TEST_NAME_ROOT ".BatchCreation.DriftCascadeConverges", WorldTestFlags)
bool FSceneGraphMassBatchCreationDriftCascadeTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// B carries a const-shared base value A lacks; C additionally carries the group-split fragment,
	// so the drifted rebuilds keep B and C in separate groups with B's building first.
	verse::entity* EntityA = Fixture.CreateContributingChild(*this);
	verse::entity* EntityB = Fixture.CreateContributingChild(*this);
	verse::entity* EntityC = Fixture.CreateContributingChild(*this);
	if (!EntityA || !EntityB || !EntityC)
	{
		return false;
	}
	FMassPhysicsCollisionSettingsFragment BaseCollision;
	BaseCollision.CollisionType = ECollisionEnabled::NoCollision;
	UTEST_TRUE(TEXT("Contributing the base const shared value to the second member succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityB, FInstancedStruct::Make(BaseCollision)));
	UTEST_TRUE(TEXT("Contributing the base const shared value to the third member succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityC, FInstancedStruct::Make(BaseCollision)));
	const FEntityMassGroupSplitTestFragment SplitFragment;
	UE::SceneGraphAPI::Mass::AddFragmentInstance(EntityC, FConstStructView::Make(SplitFragment));

	UEntityMassSiblingMutationTestProcessor* MutatorB = NewObject<UEntityMassSiblingMutationTestProcessor>();
	MutatorB->SiblingToMutate = EntityB;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(MutatorB);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(MutatorB);
	};
	UEntityMassSiblingMutationTestProcessor* MutatorC = NewObject<UEntityMassSiblingMutationTestProcessor>();
	MutatorC->SiblingToMutate = EntityC;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(MutatorC);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(MutatorC);
	};
	// The strip triggers on the mutation fragment type, which first materializes on B's drifted rebuild:
	// it fires mid-cascade and drifts C a second time, off its already-rebuilt group snapshot.
	UEntityMassConstSharedStripTestProcessor* Stripper = NewObject<UEntityMassConstSharedStripTestProcessor>();
	Stripper->SetObservedFragmentType(*FEntityMassSiblingMutationTestFragment::StaticStruct());
	Stripper->SiblingToStrip = EntityC;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Stripper);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Stripper);
	};
	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the three entities outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ EntityA, EntityB, EntityC }));

	UTEST_EQUAL(TEXT("The cascade built through three broadcasts: A's group, B's rebuild, C's re-drifted rebuild"), Counter->ExecutionCount, 3);
	UTEST_EQUAL(TEXT("All three entities were created"), Counter->ObservedEntityCount, 3);
	const FMassEntityView CascadeView = UE::SceneGraphAPI::Mass::GetEntityView(EntityC);
	UTEST_TRUE(TEXT("The twice-drifted member's Mass entity is built"), CascadeView.IsValid());
	const FEntityMassSiblingMutationTestFragment* TestFragment = CascadeView.GetFragmentDataPtr<FEntityMassSiblingMutationTestFragment>();
	UTEST_NOT_NULL(TEXT("The first drift's fragment contribution landed"), TestFragment);
	UTEST_EQUAL(TEXT("The contributed fragment carries the observer's value"), TestFragment->Value, 42);
	UTEST_NULL(TEXT("The second drift's strip removed the const shared type"), CascadeView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>());
	const FMassEntityView FirstRebuildView = UE::SceneGraphAPI::Mass::GetEntityView(EntityB);
	UTEST_TRUE(TEXT("The once-drifted member's Mass entity is built"), FirstRebuildView.IsValid());
	const FMassPhysicsCollisionSettingsFragment* Settings = FirstRebuildView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
	UTEST_NOT_NULL(TEXT("The once-drifted member keeps the const shared type"), Settings);
	UTEST_EQUAL(TEXT("The observer's const shared value replaced the base value"), Settings->CollisionType.GetValue(), ECollisionEnabled::QueryOnly);
	return true;
}

//-----------------------------------------------------------------------------
// Nested scopes are absorbed by the outermost: an inner scope closing flushes nothing, and the entity
// stays batch-pending until the outermost scope closes.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationNestedScopeTest, TEST_NAME_ROOT ".BatchCreation.NestedScopesFlushAtOutermost", WorldTestFlags)
bool FSceneGraphMassBatchCreationNestedScopeTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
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

	{
		UE::SceneGraphAPI::Mass::FScopedEntityCreationBatch OuterBatch;
		{
			UE::SceneGraphAPI::Mass::FScopedEntityCreationBatch InnerBatch;
			UTEST_TRUE(TEXT("Adding the child inside the nested scopes succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
		}
		UTEST_FALSE(TEXT("The inner scope closing flushed nothing: the entity is still batch-pending"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	}
	UTEST_TRUE(TEXT("The outermost scope closing built the entity"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	return true;
}

//-----------------------------------------------------------------------------
// A signal queued during initialize (AddInitializationSignal, accumulate phase) must survive the build's
// new-incarnation signal reset and deliver exactly once on the first build.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationInitSignalTest, TEST_NAME_ROOT ".BatchCreation.InitializeSignalDeliversOnFirstBuild", WorldTestFlags)
bool FSceneGraphMassBatchCreationInitSignalTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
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
	const FName InitSignalName(TEXT("SceneGraphMassInitTestSignal"));
	UE::SceneGraphAPI::Mass::AddInitializationSignal(Child, InitSignalName);

	int32 DeliveryCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle SignalHandle = SignalSubsystem->GetSignalDelegateByName(InitSignalName).AddLambda(
		[&DeliveryCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			DeliveryCount += Entities.Num();
		});
	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(InitSignalName).Remove(SignalHandle);
	};

	UTEST_TRUE(TEXT("Adding the child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	UTEST_EQUAL(TEXT("The initialization signal delivered exactly once on the first build"), DeliveryCount, 1);
	return true;
}

//-----------------------------------------------------------------------------
// A creation observer removing a group member from its parent mid-broadcast reenters full SceneGraph teardown
// while the member's build is mid-flight: the finalize loop must disown it (state reset by the teardown)
// without asserting, and the other member must finalize normally.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDisownMidCreateTest, TEST_NAME_ROOT ".BatchCreation.ObserverRemovesMemberMidCreate", WorldTestFlags)
bool FSceneGraphMassBatchCreationDisownMidCreateTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[2] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1])
	{
		return false;
	}

	// UTEST_* inside the scope below returns early from RunTest on failure:
	// flush whatever the early return leaves deferred before the fixture tears the world down.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	UEntityMassRemoveFromParentTestProcessor* Remover = NewObject<UEntityMassRemoveFromParentTestProcessor>();
	Remover->SiblingToRemove = Children[1];
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Remover);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Remover);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1] }));

	UTEST_TRUE(TEXT("The untouched member's Mass entity is built"), UE::SceneGraphAPI::Mass::GetEntityView(Children[0]).IsValid());
	UTEST_FALSE(TEXT("The removed member has no Mass entity"), UE::SceneGraphAPI::Mass::GetEntityView(Children[1]).IsValid());
	return true;
}

//-----------------------------------------------------------------------------
// A creation observer removing an interned const-shared type from a not-yet-built member drives the accumulating
// removal's interned-strip branch; the member's group key no longer matches its snapshot, so it rebuilds
// individually without the type.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationInternedStripTest, TEST_NAME_ROOT ".BatchCreation.ObserverStripsInternedConstShared", WorldTestFlags)
bool FSceneGraphMassBatchCreationInternedStripTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// B carries a const-shared base value A lacks, so A's group builds first and the strip lands before B builds.
	verse::entity* EntityA = Fixture.CreateContributingChild(*this);
	verse::entity* EntityB = Fixture.CreateContributingChild(*this);
	if (!EntityA || !EntityB)
	{
		return false;
	}
	FMassPhysicsCollisionSettingsFragment BaseCollision;
	BaseCollision.CollisionType = ECollisionEnabled::QueryOnly;
	UTEST_TRUE(TEXT("Contributing the base const shared value succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityB, FInstancedStruct::Make(BaseCollision)));

	UEntityMassConstSharedStripTestProcessor* Stripper = NewObject<UEntityMassConstSharedStripTestProcessor>();
	Stripper->SiblingToStrip = EntityB;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Stripper);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Stripper);
	};

	UTEST_TRUE(TEXT("Adding both entities outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ EntityA, EntityB }));

	const FMassEntityView StrippedView = UE::SceneGraphAPI::Mass::GetEntityView(EntityB);
	UTEST_TRUE(TEXT("The stripped member's Mass entity is built"), StrippedView.IsValid());
	UTEST_NULL(TEXT("The stripped const shared type did not reach the built entity"), StrippedView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>());
	const FTransformFragment* Transform = StrippedView.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The stripped member still carries its transform fragment"), Transform);
	UTEST_TRUE(TEXT("The stripped member's initial transform value is applied"), Transform->GetTransform().Equals(Fixture.InitialTransform));
	return true;
}

//-----------------------------------------------------------------------------
// One batch scope spanning adds in TWO worlds: the flush peels one world's entries per pass and builds each
// world's group against its own entity manager.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationMultiWorldTest, TEST_NAME_ROOT ".BatchCreation.MultiWorldFlushPeelsPerWorld", WorldTestFlags)
bool FSceneGraphMassBatchCreationMultiWorldTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture FixtureA;
	FSceneGraphMassTestFixture FixtureB;
	if (!FixtureA.Initialize(*this) || !FixtureB.Initialize(*this))
	{
		return false;
	}

	verse::entity* ChildA = FixtureA.CreateContributingChild(*this);
	verse::entity* ChildB = FixtureB.CreateContributingChild(*this);
	if (!ChildA || !ChildB)
	{
		return false;
	}

	{
		UE::SceneGraphAPI::Mass::FScopedEntityCreationBatch OuterBatch;
		UTEST_TRUE(TEXT("Adding the first world's child succeeds"), FixtureA.RootEntity->AddEntitiesNative({ ChildA }));
		UTEST_TRUE(TEXT("Adding the second world's child succeeds"), FixtureB.RootEntity->AddEntitiesNative({ ChildB }));
		UTEST_FALSE(TEXT("The first world's child is still batch-pending inside the scope"), UE::SceneGraphAPI::Mass::GetEntityView(ChildA).IsValid());
		UTEST_FALSE(TEXT("The second world's child is still batch-pending inside the scope"), UE::SceneGraphAPI::Mass::GetEntityView(ChildB).IsValid());
	}

	UTEST_TRUE(TEXT("The first world's child built at the outermost scope close"), UE::SceneGraphAPI::Mass::GetEntityView(ChildA).IsValid());
	UTEST_TRUE(TEXT("The second world's child built at the outermost scope close"), UE::SceneGraphAPI::Mass::GetEntityView(ChildB).IsValid());
	return true;
}

//-----------------------------------------------------------------------------
// The custom primitive data store lives on mesh_component and reaches the entity as FMassCustomPrimitiveDataFragment
// on the flush, not on the scene add: staging alone leaves the entity without the fragment.
// A re-flush overwrites the delivered value, which is what the per-player flow does on every invalidation.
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
	UTEST_NULL(TEXT("Staging delivers nothing on its own: the fragment lands on the flush"), StagedView.GetFragmentDataPtr<FMassCustomPrimitiveDataFragment>());

	MeshComponent->FlushCustomPrimitiveDataToScene();

	// The delivery adds a fragment, which moves the entity to another archetype, so the pre-flush view no longer describes it.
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

/**
 * Instantiates and initializes one of the Mass render-state processors by class path, so the tests can drive it
 * deterministically through UE::Mass::Executor instead of depending on world phase ticking.
 * Resolved by path because the processor classes are not API-exported outside MassEngine.
 */
static UMassProcessor* CreateRenderStateProcessor(FAutomationTestBase& Test, FSceneGraphMassTestFixture& Fixture, const TCHAR* ClassPath)
{
	UClass* ProcessorClass = FindObject<UClass>(nullptr, ClassPath);
	if (!ProcessorClass)
	{
		Test.AddError(FString::Printf(TEXT("Processor class %s was not found"), ClassPath));
		return nullptr;
	}
	UMassProcessor* Processor = NewObject<UMassProcessor>(GetTransientPackage(), ProcessorClass, NAME_None, RF_Transient);
	Processor->CallInitialize(Fixture.WorldWrapper.GetTestWorld(), Fixture.EntityManager->AsShared());
	return Processor;
}

/** Runs one processor over the fixture's entity manager and flushes its deferred commands. */
static void RunRenderStateProcessor(FSceneGraphMassTestFixture& Fixture, TNotNull<UMassProcessor*> Processor)
{
	UE::Mass::FProcessingContext ProcessingContext(*Fixture.EntityManager, /*InDeltaSeconds*/0.f, /*bInFlushCommandBuffer*/true);
	UMassProcessor* Processors[] = {Processor};
	UE::Mass::Executor::RunProcessorsView(Processors, ProcessingContext);
}

static const TCHAR* BatchingProcessorClassPath = TEXT("/Script/MassEngine.MassInstantiateStaticMeshAndCreateISMRenderStateProcessor");
static const TCHAR* PerMeshSetupProcessorClassPath = TEXT("/Script/MassEngine.MassStaticMeshSetupRenderStateProcessor");
static const TCHAR* DirtyInstanceProcessorClassPath = TEXT("/Script/MassEngine.MassDirtyRenderISMInstanceProcessor");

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

	UMassProcessor* BatchingProcessor = CreateRenderStateProcessor(*this, Fixture, BatchingProcessorClassPath);
	UMassProcessor* PerMeshSetupProcessor = CreateRenderStateProcessor(*this, Fixture, PerMeshSetupProcessorClassPath);
	if (!BatchingProcessor || !PerMeshSetupProcessor)
	{
		return false;
	}

	// One batching pass decides both fates; the per-mesh setup pass then picks up whatever lost its candidacy,
	// mirroring the SetupRenderState group order in the world pipeline.
	RunRenderStateProcessor(Fixture, BatchingProcessor);
	RunRenderStateProcessor(Fixture, PerMeshSetupProcessor);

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

	UMassProcessor* BatchingProcessor = CreateRenderStateProcessor(*this, Fixture, BatchingProcessorClassPath);
	if (!BatchingProcessor)
	{
		return false;
	}
	RunRenderStateProcessor(Fixture, BatchingProcessor);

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

	UMassProcessor* BatchingProcessor = CreateRenderStateProcessor(*this, Fixture, BatchingProcessorClassPath);
	if (!BatchingProcessor)
	{
		return false;
	}
	RunRenderStateProcessor(Fixture, BatchingProcessor);
	UTEST_NOT_NULL(TEXT("The mesh batches into an ISM group"), UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>());

	// Swaps the visualization shared fragment and raises MeshVisualPropertyChanged on the entity.
	MeshComponent->SetCastShadow(!MeshComponent->GetCastShadow());

	RunRenderStateProcessor(Fixture, DirtyProcessor);
	const FMassEntityView RekeyedView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is still valid"), RekeyedView.IsValid());
	UTEST_NULL(TEXT("The visual change unlinks the instance from its stale group"), RekeyedView.GetFragmentDataPtr<FMassRenderISMInstanceFragment>());
	UTEST_TRUE(TEXT("The unlinked mesh keeps its ISM candidacy"), RekeyedView.HasTag<FMassRenderISMCandidateTag>());

	RunRenderStateProcessor(Fixture, BatchingProcessor);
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

	UMassProcessor* BatchingProcessor = CreateRenderStateProcessor(*this, Fixture, BatchingProcessorClassPath);
	if (!BatchingProcessor)
	{
		return false;
	}
	// Created with a positive-determinant transform, so it batches into the non-mirrored group.
	RunRenderStateProcessor(Fixture, BatchingProcessor);
	UTEST_NOT_NULL(TEXT("The unmirrored mesh batches into an ISM group"), UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>());

	// Flip the instance transform to a negative determinant and raise only TransformChanged, exactly the pure-transform fast-path input.
	const FTransform MirroredTransform(FQuat::Identity, FVector::ZeroVector, FVector(-1.0, 1.0, 1.0));
	UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().SetTransform(MirroredTransform);
	UE::SceneGraphAPI::Mass::Signal(Child, UE::Mass::Signals::TransformChanged);

	RunRenderStateProcessor(Fixture, DirtyProcessor);
	const FMassEntityView RekeyedView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is still valid"), RekeyedView.IsValid());
	UTEST_NULL(TEXT("The sign flip unlinks the instance from its unmirrored group"), RekeyedView.GetFragmentDataPtr<FMassRenderISMInstanceFragment>());
	UTEST_TRUE(TEXT("The unlinked mesh keeps its ISM candidacy"), RekeyedView.HasTag<FMassRenderISMCandidateTag>());

	RunRenderStateProcessor(Fixture, BatchingProcessor);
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

	UMassProcessor* BatchingProcessor = CreateRenderStateProcessor(*this, Fixture, BatchingProcessorClassPath);
	if (!BatchingProcessor)
	{
		return false;
	}
	RunRenderStateProcessor(Fixture, BatchingProcessor);
	const FMassRenderISMInstanceFragment* BatchedInstance = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>();
	UTEST_NOT_NULL(TEXT("The two-sided mesh batches into an ISM group"), BatchedInstance);
	const int32 InstanceIndexBeforeFlip = BatchedInstance->InstanceIndex;

	// Flip to a negative determinant and raise only TransformChanged, as a moving mirrored instance does every frame.
	const FTransform MirroredTransform(FQuat::Identity, FVector::ZeroVector, FVector(-1.0, 1.0, 1.0));
	UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FTransformFragment>().SetTransform(MirroredTransform);
	UE::SceneGraphAPI::Mass::Signal(Child, UE::Mass::Signals::TransformChanged);

	RunRenderStateProcessor(Fixture, DirtyProcessor);
	const FMassRenderISMInstanceFragment* AfterFlip = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>();
	UTEST_NOT_NULL(TEXT("The two-sided instance stays in its group across a sign flip"), AfterFlip);
	UTEST_EQUAL(TEXT("The two-sided instance keeps its slot rather than re-keying"), AfterFlip->InstanceIndex, InstanceIndexBeforeFlip);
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

	UMassProcessor* BatchingProcessor = CreateRenderStateProcessor(*this, Fixture, BatchingProcessorClassPath);
	if (!BatchingProcessor)
	{
		return false;
	}
	RunRenderStateProcessor(Fixture, BatchingProcessor);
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

	RunRenderStateProcessor(Fixture, BatchingProcessor);
	const FMassRenderISMInstanceFragment* RebatchedInstance = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderISMInstanceFragment>();
	UTEST_NOT_NULL(TEXT("The mesh turning visible batches again"), RebatchedInstance);
	UTEST_NOT_EQUAL(TEXT("The re-batched mesh owns a live ISM instance"), RebatchedInstance->InstanceIndex, static_cast<int32>(INDEX_NONE));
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

	// A second real asset rather than an empty path, since the editor's UpdateSoftObjectPtr backfills an empty path from AssetForEditor.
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
} // SceneGraphMassTests

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
