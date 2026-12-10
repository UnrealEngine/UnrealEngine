// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AutoRTFM.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "ExecutionManager.h"
#include "HAL/IConsoleManager.h"
#include "Light/MassEngineLightFragments.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassSubsystemBase.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassPrimitiveRenderStateHelper.h"
#include "Mesh/MassRenderStateHelper.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"
#include "Misc/App.h"
#include "Misc/NotNull.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphMassTestTypes.h"
#include "SceneGraphMassWorldSupport.h"
#include "SceneGraphTestFixtures.h"
#include "SphereLightEntityComponent.h"
#include "Subsystems/SubsystemCollection.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/UnrealTemplate.h"
#include "TransformEntityComponent.h"
#include "UObject/UObjectGlobals.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.OnDemandCore"

/**
 * An editor preview world creates its Mass core for its first SceneGraph content instead of with the world.
 * An empty one hosts none of it, and the first scene entry creates it before the entering entities pick their presentation.
 * The PreviewWorld tests get the core up front from the shared fixture, so the creation by the first content is covered here.
 */
namespace SceneGraphMassTests::OnDemandCore
{

using namespace SceneGraphTestFixtures;

/** The class a request names, whose dependency chain creates the rest of the core. */
static const TCHAR* const CoreEntryClassPath = TEXT("/Script/Entity.SceneGraphMassSubsystem");

/** The Mass core of a world, by path because two of the classes are declared in private headers. */
static const TCHAR* const CoreSubsystemClassPaths[] =
{
	TEXT("/Script/MassEntity.MassEntitySubsystem"),
	TEXT("/Script/MassSignals.MassSignalSubsystem"),
	TEXT("/Script/MassEngine.MassEndOfFrameSubsystem"),
	TEXT("/Script/MassEngine.MassRenderStateTeardownSubsystem"),
	CoreEntryClassPath,
};

static constexpr int32 NumCoreSubsystems = UE_ARRAY_COUNT(CoreSubsystemClassPaths);

/**
 * Counts the core subsystems the world hosts.
 * Reports a class path that no longer resolves, so a renamed class cannot pass as an absent subsystem.
 * Reports a hosted subsystem that did not get its PostInitialize.
 */
static int32 CountCoreSubsystems(FAutomationTestBase& Test, const TNotNull<const UWorld*> World)
{
	int32 Count = 0;
	for (const TCHAR* ClassPath : CoreSubsystemClassPaths)
	{
		UClass* SubsystemClass = FindObject<UClass>(nullptr, ClassPath);
		if (!SubsystemClass)
		{
			Test.AddError(FString::Printf(TEXT("Subsystem class %s was not found"), ClassPath));
			continue;
		}
		if (const UWorldSubsystem* Subsystem = World->GetSubsystemBase(SubsystemClass))
		{
			++Count;
			if (!Subsystem->HasCalledPostInitialize())
			{
				Test.AddError(FString::Printf(TEXT("%s did not get its PostInitialize"), ClassPath));
			}
		}
	}
	return Count;
}

/**
 * Whether the test has nothing to check because editor preview worlds create their core with the world.
 * That is only expected in a run with the startup cvar off, and is an error otherwise.
 */
static bool IsOnDemandCoreOff(FAutomationTestBase& Test)
{
	if (UMassSubsystemBase::DoesCoreWaitForRequest(EWorldType::EditorPreview))
	{
		return false;
	}
	const IConsoleVariable* OnDemandCoreCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Mass.OnDemandCoreInPreviewWorlds"));
	if (OnDemandCoreCVar != nullptr && !OnDemandCoreCVar->GetBool())
	{
		Test.AddInfo(TEXT("The on-demand core cvar is off, so editor preview worlds create their Mass core with the world"));
	}
	else
	{
		Test.AddError(TEXT("Editor preview worlds do not wait for a request although the on-demand core cvar is on"));
	}
	return true;
}

/** A refused request logs these two warnings, which the tests that provoke one expect. */
static void ExpectRefusedRequestWarnings(FAutomationTestBase& Test)
{
	constexpr int32 OneOrMoreOccurrences = 0;
	Test.AddExpectedError(TEXT("cannot take its Mass core now"), EAutomationExpectedErrorFlags::Contains, OneOrMoreOccurrences);
	Test.AddExpectedError(TEXT("Mass core request refused"), EAutomationExpectedErrorFlags::Contains, OneOrMoreOccurrences);
}

#if UE_AUTORTFM_ENABLED
/** Whether AutoRTFM::Transact runs its work in a transaction here, which takes the AutoRTFM runtime switched on. */
static bool CanRunTransactions()
{
	bool bIsTransactional = false;
	AutoRTFM::Transact([&bIsTransactional]()
	{
		bIsTransactional = AutoRTFM::IsTransactional();
	});
	return bIsTransactional;
}
#endif // UE_AUTORTFM_ENABLED

/**
 * Collects garbage, then has the registry destroy the typed elements the collected entities gave up.
 * That destruction is where the registry warns about an element something still references.
 */
static void CollectGarbageAndDestroyReleasedElements()
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	if (UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance())
	{
		Registry->ProcessDeferredElementsToDestroy();
	}
}

/**
 * An editor preview world with its root simulation entity and nothing requested, so EntityManager stays null.
 * The base Initialize requests the core up front.
 * The base children are created under the root, which is itself a first scene entry, so this fixture builds its own.
 */
struct FOnDemandCoreWorldFixture : public FSceneGraphGameWorldFixture
{
	bool Initialize(FAutomationTestBase& Test)
	{
		if (!WorldWrapper.CreateTestWorld(EWorldType::EditorPreview))
		{
			Test.AddError(TEXT("Failed to create the editor preview test world"));
			return false;
		}
		FExecutionManager::Get().Execute(0.f);
		RootEntity = ResolveRootSimulationEntity(Test, WorldWrapper.GetTestWorld());
		return RootEntity != nullptr;
	}

	/** An entity with a transform that never entered a scene. */
	verse::entity* CreateUnparentedChild()
	{
		verse::entity* Child = NewObject<verse::entity>(WorldWrapper.GetTestWorld(), NAME_None, RF_Transient);
		Child->GetOrCreateComponentByType<verse::transform_component>();
		return Child;
	}

	/** CreateUnparentedChild plus one component of the requested class on it. */
	template <typename TComponent>
	TComponent* CreateUnparentedChildWith(FAutomationTestBase& Test, verse::entity*& OutChild)
	{
		OutChild = CreateUnparentedChild();
		TComponent* Component = OutChild->GetOrCreateComponentByType<TComponent>();
		if (!Component)
		{
			Test.AddError(TEXT("Failed to add the component to the unparented child"));
		}
		return Component;
	}

	/** CreateUnparentedChildWith a mesh_component bound to the engine cube. */
	verse::mesh_component* CreateUnparentedMeshChild(FAutomationTestBase& Test, verse::entity*& OutChild)
	{
		verse::mesh_component* MeshComponent = CreateUnparentedChildWith<verse::mesh_component>(Test, OutChild);
		if (!MeshComponent || !BindCubeMesh(Test, MeshComponent))
		{
			return nullptr;
		}
		return MeshComponent;
	}
};

/** Counts warnings even where the project suppresses them (bSuppressLogWarnings), for the test that asserts on the warning total. */
class FWarningCountingTestBase : public FAutomationTestBase
{
public:
	using FAutomationTestBase::FAutomationTestBase;

	virtual bool SuppressLogWarnings() override
	{
		return false;
	}
};

} // namespace SceneGraphMassTests::OnDemandCore

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreEmptyEditorPreviewWorldHostsNoMassCoreTest, UE_TEST_NAME_ROOT ".EmptyEditorPreviewWorldHostsNoMassCore"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreEmptyEditorPreviewWorldHostsNoMassCoreTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}

	FOnDemandCoreWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_EQUAL(TEXT("An editor preview world with only its root entity hosts none of the Mass core"), CountCoreSubsystems(*this, World), 0);

	// What a draw of the preview world does, a thumbnail scene with no SceneGraph content for example.
	World->SendAllEndOfFrameUpdates();
	return TestEqual(TEXT("Drawing the empty world creates none of the Mass core"), CountCoreSubsystems(*this, World), 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreFirstSceneEntryCreatesTheCoreBeforeThePickTest, UE_TEST_NAME_ROOT ".FirstSceneEntryCreatesTheCoreBeforeThePick"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreFirstSceneEntryCreatesTheCoreBeforeThePickTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	FOnDemandCoreWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* MeshChild = nullptr;
	verse::entity* LightChild = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateUnparentedMeshChild(*this, MeshChild);
	verse::sphere_light_component* Light = Fixture.CreateUnparentedChildWith<verse::sphere_light_component>(*this, LightChild);
	if (!MeshComponent || !Light)
	{
		return false;
	}

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_EQUAL(TEXT("The world hosts none of the Mass core before its first scene entry"), CountCoreSubsystems(*this, World), 0);
	UTEST_TRUE(TEXT("Adding the mesh and the light to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ MeshChild, LightChild }));

	bool bSuccess = TestEqual(TEXT("The first scene entry creates the whole Mass core"), CountCoreSubsystems(*this, World), NumCoreSubsystems);

	// The static implementation derives from FMeshEntityComponentImpl, the Mass one does not.
	// A pick sticks, so a mesh that picked before the core existed keeps the static implementation.
	bSuccess &= TestNull(TEXT("The mesh takes the Mass implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
	bSuccess &= TestTrue(TEXT("The mesh entity has a Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(MeshChild).IsValid());
	bSuccess &= TestNull(TEXT("The light has no proxy actor component"), Light->GetProxyLightComponent());
	const FMassEntityView LightView = UE::SceneGraphAPI::Mass::GetEntityView(LightChild);
	bSuccess &= TestTrue(TEXT("The light entity has a Mass representation"), LightView.IsValid());
	bSuccess &= TestTrue(TEXT("The light fragment is contributed"), LightView.IsValid() && LightView.GetFragmentDataPtr<FMassLightFragment>() != nullptr);

	const UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	verse::entity* SecondMeshChild = nullptr;
	if (!Fixture.CreateUnparentedMeshChild(*this, SecondMeshChild))
	{
		return false;
	}
	bSuccess &= TestTrue(TEXT("Adding a second mesh to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ SecondMeshChild }));
	bSuccess &= TestTrue(TEXT("A later scene entry keeps the entity subsystem the first one created"), World->GetSubsystem<UMassEntitySubsystem>() == EntitySubsystem);
	bSuccess &= TestTrue(TEXT("The second mesh entity has a Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(SecondMeshChild).IsValid());

	// Removed while the world still has its context, so the render state is not left to the world wrapper's teardown.
	bSuccess &= TestTrue(TEXT("Removing the mesh from the scene succeeds"), MeshChild->RemoveFromParentNative());
	bSuccess &= TestTrue(TEXT("Removing the light from the scene succeeds"), LightChild->RemoveFromParentNative());
	bSuccess &= TestTrue(TEXT("Removing the second mesh from the scene succeeds"), SecondMeshChild->RemoveFromParentNative());
	return bSuccess;
}

// A process that cannot render creates no render state and still sets the created tag, so the render state itself is only checked where it can.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreFirstContentAddedAndDrawnInOneFrameRunsTheEndOfFramePassTest
	, UE_TEST_NAME_ROOT ".FirstContentAddedAndDrawnInOneFrameRunsTheEndOfFramePass", SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreFirstContentAddedAndDrawnInOneFrameRunsTheEndOfFramePassTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	// The test reads the proxy tag on the mesh's own entity, and AutoISM would give the proxy to a group entity instead.
	FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	FScopedBoolCVar DeferTransformPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};
	FOnDemandCoreWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateUnparentedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_EQUAL(TEXT("The world hosts none of the Mass core before its first scene entry"), CountCoreSubsystems(*this, World), 0);
	UTEST_TRUE(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	verse::transform_component* TransformComponent = Child->GetComponentByType<verse::transform_component>();
	UTEST_NOT_NULL(TEXT("The mesh child has a transform component"), TransformComponent);
	const FTransform MovedTransform(FVector(100.0, 200.0, 300.0));
	TransformComponent->SetGlobalFTransform(MovedTransform);
	const FTransformFragment* TransformFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The Mass entity carries a transform fragment"), TransformFragment);
	UTEST_FALSE(TEXT("The move is not yet published before the send"), TransformFragment->GetTransform().GetLocation().Equals(MovedTransform.GetLocation()));

	// The draw that follows the first content in the same frame.
	// The execution manager has not run since the core was created, so the end-of-frame subsystem's own listener is what runs the pass.
	World->SendAllEndOfFrameUpdates();
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The entity has a Mass representation"), View.IsValid());
	TransformFragment = View.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The Mass entity still carries a transform fragment"), TransformFragment);
	bool bSuccess = TestTrue(TEXT("The send published the move"), TransformFragment->GetTransform().GetLocation().Equals(MovedTransform.GetLocation()));
	bSuccess &= TestTrue(TEXT("The send tagged the mesh's render state as created"), View.HasTag<FMassSceneProxyCreatedTag>());
	if (FApp::CanEverRender())
	{
		const FMassPrimitiveRenderStateFragment* RenderStateFragment = View.GetFragmentDataPtr<FMassPrimitiveRenderStateFragment>();
		bSuccess &= TestTrue(TEXT("The send created the mesh's render state"), RenderStateFragment != nullptr && RenderStateFragment->HasRenderStateHelper()
			&& RenderStateFragment->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>().IsRenderStateCreated());
	}

	bSuccess &= TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return bSuccess;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreLateCoreWorldTearsDownWithoutWarningTest
	, SceneGraphMassTests::OnDemandCore::FWarningCountingTestBase, UE_TEST_NAME_ROOT ".LateCoreWorldTearsDownWithoutWarning"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreLateCoreWorldTearsDownWithoutWarningTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}

	// Entities earlier tests left behind are collected first, so their warnings stay out of this test's count.
	CollectGarbageAndDestroyReleasedElements();
	const int32 WarningsBeforeWorld = ExecutionInfo.GetWarningTotal();

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FScopedBoolCVar EnableMassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, true};
	{
		FOnDemandCoreWorldFixture Fixture;
		if (!Fixture.Initialize(*this))
		{
			return false;
		}

		verse::entity* MeshChild = nullptr;
		verse::entity* LightChild = nullptr;
		if (!Fixture.CreateUnparentedMeshChild(*this, MeshChild) || !Fixture.CreateUnparentedChildWith<verse::sphere_light_component>(*this, LightChild))
		{
			return false;
		}

		UWorld* World = Fixture.WorldWrapper.GetTestWorld();
		UTEST_EQUAL(TEXT("The world hosts none of the Mass core before its first scene entry"), CountCoreSubsystems(*this, World), 0);
		UTEST_TRUE(TEXT("Adding the mesh and the light to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ MeshChild, LightChild }));
		UTEST_TRUE(TEXT("The mesh entity has a Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(MeshChild).IsValid());
		UTEST_TRUE(TEXT("The light entity has a Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(LightChild).IsValid());

		// The draw builds the render state the teardown then has to release.
		World->SendAllEndOfFrameUpdates();
		// Both stay in the scene, and the fixture destroys the world as it goes out of scope.
	}

	CollectGarbageAndDestroyReleasedElements();
	return TestEqual(TEXT("Tearing the world down and collecting its entities logs no warning"), ExecutionInfo.GetWarningTotal(), WarningsBeforeWorld);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreRefusedRequestCreatesNothingAndCanBeRetriedTest
	, UE_TEST_NAME_ROOT ".RefusedRequestCreatesNothingAndCanBeRetried", SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreRefusedRequestCreatesNothingAndCanBeRetriedTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}

	// A refusal reports through a testable ensure, which logs a warning under this scope.
	const UE::Mass::Test::FInProgressTestScope TestScope;
	ExpectRefusedRequestWarnings(*this);

	FOnDemandCoreWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UWorld* World = Fixture.WorldWrapper.GetTestWorld();

	World->bIsTearingDown = true;
	bool bSuccess = TestFalse(TEXT("A request for a world that is tearing down is refused"), UE::SceneGraphAPI::Mass::RequestMassCore(World));
	World->bIsTearingDown = false;
	bSuccess &= TestEqual(TEXT("The request refused for the teardown creates none of the Mass core"), CountCoreSubsystems(*this, World), 0);

	{
		FScopedBoolCVar DisableMassSubsystems{TEXT("mass.RuntimeSubsystemsEnabled"), false};
		bSuccess &= TestFalse(TEXT("A request made while the Mass subsystems are disabled creates nothing"), UE::SceneGraphAPI::Mass::RequestMassCore(World));
	}
	bSuccess &= TestEqual(TEXT("The world still hosts none of the Mass core"), CountCoreSubsystems(*this, World), 0);

	bSuccess &= TestTrue(TEXT("The same world takes its core on the next valid request"), UE::SceneGraphAPI::Mass::RequestMassCore(World));
	bSuccess &= TestEqual(TEXT("The valid request creates the whole Mass core"), CountCoreSubsystems(*this, World), NumCoreSubsystems);
	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreRequestDuringPostInitializeDispatchCreatesTheCoreTest
	, UE_TEST_NAME_ROOT ".RequestDuringPostInitializeDispatchCreatesTheCore", SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreRequestDuringPostInitializeDispatchCreatesTheCoreTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};

	// The world runs PostInitialize on the subsystems it has, in the order it created them, and on the ones added meanwhile.
	// A core requested from a subsystem's PostInitialize is therefore created at once and gets its own PostInitialize later in the same pass.
	// CountCoreSubsystems reports a subsystem that did not get it, and the test fails on the ensure a second PostInitialize raises.
	bool bSuccess = true;
	for (const EEntityMassCoreRequestPoint RequestPoint : { EEntityMassCoreRequestPoint::PostInitializeBeforeSuper, EEntityMassCoreRequestPoint::PostInitializeAfterSuper })
	{
		FOnDemandCoreWorldFixture Fixture;
		{
			// The test subsystem joins the worlds created under the flag.
			TGuardValue<EEntityMassCoreRequestPoint> RequestPointGuard(UEntityMassCoreRequestingTestSubsystem::RequestPoint, RequestPoint);
			TGuardValue<bool> CreateRequestingSubsystem(UEntityMassCoreRequestingTestSubsystem::bCreateInNewWorlds, true);
			if (!Fixture.Initialize(*this))
			{
				return false;
			}
		}

		UWorld* World = Fixture.WorldWrapper.GetTestWorld();
		const UEntityMassCoreRequestingTestSubsystem* RequestingSubsystem = World->GetSubsystem<UEntityMassCoreRequestingTestSubsystem>();
		UTEST_NOT_NULL(TEXT("The world has the requesting test subsystem"), RequestingSubsystem);
		UTEST_TRUE(TEXT("The test subsystem requested the core while the world dispatched PostInitialize"), RequestingSubsystem->bHasRequested);
		bSuccess &= TestTrue(TEXT("The request made during the dispatch is accepted"), RequestingSubsystem->bRequestResult);
		bSuccess &= TestEqual(TEXT("The world hosts the whole Mass core once it is initialized"), CountCoreSubsystems(*this, World), NumCoreSubsystems);

		verse::entity* Child = nullptr;
		verse::mesh_component* MeshComponent = Fixture.CreateUnparentedMeshChild(*this, Child);
		if (!MeshComponent)
		{
			return false;
		}
		bSuccess &= TestTrue(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
		bSuccess &= TestNull(TEXT("The mesh takes the Mass implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
		bSuccess &= TestTrue(TEXT("The mesh entity has a Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
		World->SendAllEndOfFrameUpdates();
		bSuccess &= TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	}
	return bSuccess;
}

// Runs with the on-demand core on and off: content added while a world dispatches PostInitialize has to end up the same in both.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreSceneEntryDuringPostInitializeDispatchPicksTheMassPresentationTest
	, UE_TEST_NAME_ROOT ".SceneEntryDuringPostInitializeDispatchPicksTheMassPresentation", SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreSceneEntryDuringPostInitializeDispatchPicksTheMassPresentationTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	// The test reads the proxy tag on the mesh's own entity, and AutoISM would give the proxy to a group entity instead.
	FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	FOnDemandCoreWorldFixture Fixture;
	{
		// The test subsystem adds a mesh entity under the root entity from its PostInitialize.
		// The entity picks its presentation and builds its Mass entity before the Mass core had its PostInitialize.
		// That is what a core created with the world gives a subsystem dispatched ahead of the Mass ones.
		TGuardValue<EEntityMassCoreRequestPoint> RequestPointGuard(UEntityMassCoreRequestingTestSubsystem::RequestPoint
			, EEntityMassCoreRequestPoint::SceneEntryInPostInitialize);
		TGuardValue<bool> CreateRequestingSubsystem(UEntityMassCoreRequestingTestSubsystem::bCreateInNewWorlds, true);
		if (!Fixture.Initialize(*this))
		{
			return false;
		}
	}

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	const UEntityMassCoreRequestingTestSubsystem* RequestingSubsystem = World->GetSubsystem<UEntityMassCoreRequestingTestSubsystem>();
	UTEST_NOT_NULL(TEXT("The world has the requesting test subsystem"), RequestingSubsystem);
	UTEST_TRUE(TEXT("The test subsystem found the root entity in its PostInitialize"), RequestingSubsystem->bHasRequested);
	UTEST_TRUE(TEXT("Adding the mesh entity during the dispatch succeeds"), RequestingSubsystem->bRequestResult);
	bool bSuccess = TestEqual(TEXT("The world hosts the whole Mass core once it is initialized"), CountCoreSubsystems(*this, World), NumCoreSubsystems);

	verse::entity* Entity = Cast<verse::entity>(RequestingSubsystem->AddedEntity.Get());
	UTEST_NOT_NULL(TEXT("The entity added during the dispatch is alive"), Entity);
	const verse::mesh_component* MeshComponent = Entity->GetComponentByType<verse::mesh_component>();
	UTEST_NOT_NULL(TEXT("The entity has its mesh component"), MeshComponent);
	bSuccess &= TestNull(TEXT("The mesh takes the Mass implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
	bSuccess &= TestTrue(TEXT("The entity has a Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(Entity).IsValid());

	// The entity was built before the entity manager set up its observers, so the draw is what shows the render state pipeline still serves it.
	World->SendAllEndOfFrameUpdates();
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Entity);
	UTEST_TRUE(TEXT("The entity keeps its Mass representation through a draw"), View.IsValid());
	bSuccess &= TestTrue(TEXT("The draw tagged the mesh's render state as created"), View.HasTag<FMassSceneProxyCreatedTag>());
	if (FApp::CanEverRender())
	{
		const FMassPrimitiveRenderStateFragment* RenderStateFragment = View.GetFragmentDataPtr<FMassPrimitiveRenderStateFragment>();
		bSuccess &= TestTrue(TEXT("The draw created the mesh's render state"), RenderStateFragment != nullptr && RenderStateFragment->HasRenderStateHelper()
			&& RenderStateFragment->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>().IsRenderStateCreated());
	}
	bSuccess &= TestTrue(TEXT("Removing the entity from the scene succeeds"), Entity->RemoveFromParentNative());
	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreGameWorldIsLeftAloneByARequestTest, UE_TEST_NAME_ROOT ".GameWorldIsLeftAloneByARequest"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreGameWorldIsLeftAloneByARequestTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this, EWorldType::Game))
	{
		return false;
	}
	UWorld* World = Fixture.WorldWrapper.GetTestWorld();

	const UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	bool bSuccess = TestEqual(TEXT("A game world hosts the whole Mass core from its creation"), CountCoreSubsystems(*this, World), NumCoreSubsystems);
	bSuccess &= TestFalse(TEXT("A request for a world whose type does not wait has nothing to do"), UE::SceneGraphAPI::Mass::RequestMassCore(World));
	bSuccess &= TestTrue(TEXT("The request leaves the entity subsystem in place"), World->GetSubsystem<UMassEntitySubsystem>() == EntitySubsystem);
	bSuccess &= TestEqual(TEXT("The request leaves the Mass core as it was"), CountCoreSubsystems(*this, World), NumCoreSubsystems);
	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreComponentAddedToAnEntityInTheSceneTakesTheMassImplementationTest
	, UE_TEST_NAME_ROOT ".ComponentAddedToAnEntityInTheSceneTakesTheMassImplementation", SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreComponentAddedToAnEntityInTheSceneTakesTheMassImplementationTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	// The test reads the proxy tag on the mesh's own entity, and AutoISM would give the proxy to a group entity instead.
	FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	FOnDemandCoreWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// Adding a component requests nothing, so the mesh relies on the request its entity made when it entered the scene with nothing to present.
	verse::entity* Child = Fixture.CreateUnparentedChild();
	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_EQUAL(TEXT("The world hosts none of the Mass core before its first scene entry"), CountCoreSubsystems(*this, World), 0);
	UTEST_TRUE(TEXT("Adding the entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	bool bSuccess = TestEqual(TEXT("An entity with nothing to present creates the whole Mass core when it enters the scene")
		, CountCoreSubsystems(*this, World), NumCoreSubsystems);

	verse::mesh_component* MeshComponent = Child->GetOrCreateComponentByType<verse::mesh_component>();
	UTEST_NOT_NULL(TEXT("The mesh component is added to the entity in the scene"), MeshComponent);
	UTEST_TRUE(TEXT("The mesh component takes the cube mesh"), BindCubeMesh(*this, MeshComponent));
	bSuccess &= TestNull(TEXT("The mesh takes the Mass implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());

	// A mesh with no implementation at all would pass the check above, so the draw has to show a render state on the entity.
	World->SendAllEndOfFrameUpdates();
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The entity has a Mass representation"), View.IsValid());
	bSuccess &= TestTrue(TEXT("The draw tagged the mesh's render state as created"), View.HasTag<FMassSceneProxyCreatedTag>());
	bSuccess &= TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreComponentAddedToTheRootEntityKeepsTheStaticImplementationTest
	, UE_TEST_NAME_ROOT ".ComponentAddedToTheRootEntityKeepsTheStaticImplementation", SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreComponentAddedToTheRootEntityKeepsTheStaticImplementationTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FOnDemandCoreWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// The root entity is initialized with its world and nothing adds it to a parent, so a component added to it picks with no request made.
	// A root entity gets no Mass entity in any world, so its components never pick Mass and the pick is not reported.
	verse::mesh_component* MeshComponent = Fixture.RootEntity->GetOrCreateComponentByType<verse::mesh_component>();
	UTEST_NOT_NULL(TEXT("The mesh component is added to the root entity"), MeshComponent);
	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	bool bSuccess = TestEqual(TEXT("A component added to the root entity creates none of the Mass core"), CountCoreSubsystems(*this, World), 0);
	bSuccess &= TestNotNull(TEXT("The mesh keeps the static implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCorePickBeforeARequestIsReportedTest, UE_TEST_NAME_ROOT ".PickBeforeARequestIsReported"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCorePickBeforeARequestIsReportedTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}

	// The pick made before a request reports through a testable ensure, which logs a warning under this scope.
	const UE::Mass::Test::FInProgressTestScope TestScope;
	constexpr int32 OneOrMoreOccurrences = 0;
	AddExpectedError(TEXT("picks its presentation in world"), EAutomationExpectedErrorFlags::Contains, OneOrMoreOccurrences);

	FOnDemandCoreWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// No scene entry leads to a pick ahead of its request, so the test asks the question the pick asks, for an entity that is not in the scene.
	const verse::entity* Child = Fixture.CreateUnparentedChild();
	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	bool bSuccess = TestTrue(TEXT("The world waits for a request"), UMassSubsystemBase::IsCoreAwaitingRequest(World));
	bSuccess &= TestFalse(TEXT("A pick made before any request finds no Mass core"), UE::SceneGraphMass::DoesWorldHostMassEntities(Child));
	bSuccess &= TestEqual(TEXT("The pick creates none of the Mass core"), CountCoreSubsystems(*this, World), 0);

	bSuccess &= TestTrue(TEXT("The request creates the Mass core"), UE::SceneGraphAPI::Mass::RequestMassCore(World));
	bSuccess &= TestFalse(TEXT("The world no longer waits for a request"), UMassSubsystemBase::IsCoreAwaitingRequest(World));
	bSuccess &= TestTrue(TEXT("A pick made after the request finds the Mass core"), UE::SceneGraphMass::DoesWorldHostMassEntities(Child));
	return bSuccess;
}

namespace SceneGraphMassTests::OnDemandCore
{

/**
 * Adds the requesting test subsystem to a world that finished its initialization, the way a module load adds the subsystems it brings.
 * The subsystem makes its request from the given point while the world's collection is adding it.
 */
static const UEntityMassCoreRequestingTestSubsystem* ActivateRequestingSubsystem(const TNotNull<UWorld*> World, const EEntityMassCoreRequestPoint RequestPoint)
{
	TGuardValue<EEntityMassCoreRequestPoint> RequestPointGuard(UEntityMassCoreRequestingTestSubsystem::RequestPoint, RequestPoint);
	TGuardValue<const UWorld*> LateCreationWorldGuard(UEntityMassCoreRequestingTestSubsystem::LateCreationWorld, World);
	FSubsystemCollectionBase::ActivateExternalSubsystem(UEntityMassCoreRequestingTestSubsystem::StaticClass());
	return World->GetSubsystem<UEntityMassCoreRequestingTestSubsystem>();
}

} // namespace SceneGraphMassTests::OnDemandCore

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreRequestFromALateAddedSubsystemCreatesTheCoreTest
	, UE_TEST_NAME_ROOT ".RequestFromALateAddedSubsystemCreatesTheCore", SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreRequestFromALateAddedSubsystemCreatesTheCoreTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};

	// The first request is made while the world's collection is still adding the requesting subsystem.
	// The activation of the core then only queues its entry class in that collection, and the request's own lookup of the class creates it.
	// The second is made from the subsystem's PostInitialize, which the world calls once that add is done.
	bool bSuccess = true;
	for (const EEntityMassCoreRequestPoint RequestPoint : { EEntityMassCoreRequestPoint::Initialize, EEntityMassCoreRequestPoint::PostInitializeAfterSuper })
	{
		FOnDemandCoreWorldFixture Fixture;
		if (!Fixture.Initialize(*this))
		{
			return false;
		}

		UWorld* World = Fixture.WorldWrapper.GetTestWorld();
		const UEntityMassCoreRequestingTestSubsystem* RequestingSubsystem = ActivateRequestingSubsystem(World, RequestPoint);
		UTEST_NOT_NULL(TEXT("The world has the requesting test subsystem"), RequestingSubsystem);
		UTEST_TRUE(TEXT("The test subsystem requested the core while it was added"), RequestingSubsystem->bHasRequested);
		bSuccess &= TestTrue(TEXT("The request made while the subsystem is added is accepted"), RequestingSubsystem->bRequestResult);
		bSuccess &= TestEqual(TEXT("The request creates the whole Mass core"), CountCoreSubsystems(*this, World), NumCoreSubsystems);

		verse::entity* Child = nullptr;
		verse::mesh_component* MeshComponent = Fixture.CreateUnparentedMeshChild(*this, Child);
		if (!MeshComponent)
		{
			return false;
		}
		bSuccess &= TestTrue(TEXT("Adding the mesh entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
		bSuccess &= TestNull(TEXT("The mesh takes the Mass implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
		bSuccess &= TestTrue(TEXT("The mesh entity has a Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
		bSuccess &= TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	}
	return bSuccess;
}

namespace SceneGraphMassTests::OnDemandCore
{

/** Counts the core subsystems that exist under the world, without the lookup that creates a subsystem its collection has queued. */
static int32 CountExistingCoreSubsystems(const TNotNull<const UWorld*> World)
{
	int32 Count = 0;
	for (const TCHAR* ClassPath : CoreSubsystemClassPaths)
	{
		const UClass* SubsystemClass = FindObject<UClass>(nullptr, ClassPath);
		if (SubsystemClass != nullptr && FindObjectWithOuter(World, SubsystemClass) != nullptr)
		{
			++Count;
		}
	}
	return Count;
}

} // namespace SceneGraphMassTests::OnDemandCore

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreEntityManagerPostInitializesOnceTheWholeCoreExistsTest
	, UE_TEST_NAME_ROOT ".EntityManagerPostInitializesOnceTheWholeCoreExists", SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreEntityManagerPostInitializesOnceTheWholeCoreExistsTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}

	// The entity manager instantiates its observers in its PostInitialize, and an observer may look up any core subsystem there.
	// The world calls PostInitialize on a subsystem it is given late once the outermost add is done, when the whole core is initialized.
	// The first path activates the core from outside any add.
	// The second requests it from the Initialize of a subsystem the world is adding, so the request's own lookup creates the core inside that add.
	// The third requests it from that subsystem's PostInitialize, which the world calls when the add is done.
	enum class ERequestPath : uint8
	{
		DirectRequest,
		LateSubsystemInitialize,
		LateSubsystemPostInitialize,
	};
	bool bSuccess = true;
	for (const ERequestPath RequestPath : { ERequestPath::DirectRequest, ERequestPath::LateSubsystemInitialize, ERequestPath::LateSubsystemPostInitialize })
	{
		FOnDemandCoreWorldFixture Fixture;
		if (!Fixture.Initialize(*this))
		{
			return false;
		}
		UWorld* World = Fixture.WorldWrapper.GetTestWorld();

		int32 NumPostInitializations = 0;
		int32 NumCoreSubsystemsAtPostInitialize = 0;
		{
			TGuardValue<TFunction<void(UObject&)>> RecordGuard(UEntityMassManagerPostInitializeRecordingTestProcessor::OnInitialized
				, [World, &NumPostInitializations, &NumCoreSubsystemsAtPostInitialize](UObject& Owner)
				{
					if (Owner.GetWorld() == World)
					{
						++NumPostInitializations;
						NumCoreSubsystemsAtPostInitialize = CountExistingCoreSubsystems(World);
					}
				});
			if (RequestPath == ERequestPath::DirectRequest)
			{
				bSuccess &= TestTrue(TEXT("The direct request is accepted"), UE::SceneGraphAPI::Mass::RequestMassCore(World));
			}
			else
			{
				const EEntityMassCoreRequestPoint RequestPoint = RequestPath == ERequestPath::LateSubsystemInitialize
					? EEntityMassCoreRequestPoint::Initialize
					: EEntityMassCoreRequestPoint::PostInitializeAfterSuper;
				const UEntityMassCoreRequestingTestSubsystem* RequestingSubsystem = ActivateRequestingSubsystem(World, RequestPoint);
				UTEST_NOT_NULL(TEXT("The world has the requesting test subsystem"), RequestingSubsystem);
				bSuccess &= TestTrue(TEXT("The request made while the subsystem is added is accepted"), RequestingSubsystem->bRequestResult);
			}
		}

		const TCHAR* RequestPathName = RequestPath == ERequestPath::DirectRequest
			? TEXT("Direct request")
			: (RequestPath == ERequestPath::LateSubsystemInitialize ? TEXT("Request from a late subsystem's Initialize") : TEXT("Request from a late subsystem's PostInitialize"));
		bSuccess &= TestEqual(*FString::Printf(TEXT("%s: the entity manager post-initialized once"), RequestPathName), NumPostInitializations, 1);
		bSuccess &= TestEqual(*FString::Printf(TEXT("%s: the whole Mass core existed when the entity manager post-initialized"), RequestPathName)
			, NumCoreSubsystemsAtPostInitialize, NumCoreSubsystems);
	}
	return bSuccess;
}

#if UE_AUTORTFM_ENABLED
// The two transaction tests exist only where UE_AUTORTFM_ENABLED is set, and run only where its runtime is on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreFirstSceneEntryInACommittedTransactionCreatesTheCoreTest
	, UE_TEST_NAME_ROOT ".FirstSceneEntryInACommittedTransactionCreatesTheCore", SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreFirstSceneEntryInACommittedTransactionCreatesTheCoreTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}
	if (!CanRunTransactions())
	{
		AddInfo(TEXT("The AutoRTFM runtime is off, so there is no transaction to add content in"));
		return true;
	}

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FOnDemandCoreWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateUnparentedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_EQUAL(TEXT("The world hosts none of the Mass core before its first scene entry"), CountCoreSubsystems(*this, World), 0);

	bool bAdded = false;
	verse::simulation_entity* RootEntity = Fixture.RootEntity;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&bAdded, RootEntity, Child]()
	{
		bAdded = RootEntity->AddEntitiesNative({ Child });
	});

	bool bSuccess = TestTrue(TEXT("The transaction commits"), Result == AutoRTFM::ETransactionResult::Committed);
	bSuccess &= TestTrue(TEXT("Adding the mesh entity to the scene succeeds"), bAdded);
	bSuccess &= TestEqual(TEXT("The first scene entry creates the whole Mass core"), CountCoreSubsystems(*this, World), NumCoreSubsystems);
	bSuccess &= TestNull(TEXT("The mesh takes the Mass implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
	bSuccess &= TestTrue(TEXT("The mesh entity has a Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	World->SendAllEndOfFrameUpdates();
	bSuccess &= TestTrue(TEXT("The mesh entity keeps its Mass representation through a draw"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	bSuccess &= TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassOnDemandCoreCoreOutlivesAnAbortedTransactionTest
	, UE_TEST_NAME_ROOT ".CoreOutlivesAnAbortedTransaction", SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassOnDemandCoreCoreOutlivesAnAbortedTransactionTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassTests::OnDemandCore;

	if (IsOnDemandCoreOff(*this))
	{
		return !HasAnyErrors();
	}
	if (!CanRunTransactions())
	{
		AddInfo(TEXT("The AutoRTFM runtime is off, so there is no transaction to roll back"));
		return true;
	}

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FOnDemandCoreWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateUnparentedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_EQUAL(TEXT("The world hosts none of the Mass core before its first scene entry"), CountCoreSubsystems(*this, World), 0);

	verse::simulation_entity* RootEntity = Fixture.RootEntity;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([RootEntity, Child]()
	{
		RootEntity->AddEntitiesNative({ Child });
		AutoRTFM::AbortTransaction();
	});

	bool bSuccess = TestTrue(TEXT("The transaction aborts"), Result == AutoRTFM::ETransactionResult::AbortedByRequest);
	bSuccess &= TestEqual(TEXT("The Mass core outlives the rollback"), CountCoreSubsystems(*this, World), NumCoreSubsystems);
	bSuccess &= TestNull(TEXT("The rollback takes the entity back out of the scene"), Child->GetParentNative());

	// The same entity enters again, outside any transaction, into the core the rolled back entry left behind.
	bSuccess &= TestTrue(TEXT("Adding the mesh entity to the scene succeeds after the rollback"), RootEntity->AddEntitiesNative({ Child }));
	bSuccess &= TestNull(TEXT("The mesh takes the Mass implementation"), MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>());
	bSuccess &= TestTrue(TEXT("The mesh entity has a Mass representation"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	World->SendAllEndOfFrameUpdates();
	bSuccess &= TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return bSuccess;
}
#endif // UE_AUTORTFM_ENABLED

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
