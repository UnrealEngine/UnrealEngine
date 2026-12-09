// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CompositeExecutionPhase.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "Materials/Material.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"
#include "Misc/App.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "Templates/Function.h"
#include "TransformEntityComponent.h"
#include "UpdateConnector.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.FrameLatency"

// Physics writes a simulated body's pose to its transform_component late in the frame (FVerseRigidBody::OnPostPhysicsTick).
// Whatever presents the mesh must draw that pose in the same frame, or the mesh trails its own simulation by a frame.
// Each scenario ticks a real game world, moves the mesh from an EndPhysics function, and reads the render-side bounds at the end of that frame.
//
// Frame N.
//
//  Tick group         Shared                                  Per-mesh primitive                              Auto-ISM instance
//  -----------------  --------------------------------------  ----------------------------------------------  ----------------------------------------------------
//  TG_PrePhysics      SceneGraph PrePhysics node
//                       queued poses -> FTransformFragment
//                       raises TransformChanged, for the simulation consumers
//  TG_EndPhysics      physics post tick
//                       simulated pose -> SceneGraph queue
//  before FrameEnd    mesh_component render transform override
//                       raises RenderTransformChanged
//  end of frame       SendAllEndOfFrameUpdates: the Mass end-of-frame pass runs at the exit of the SceneGraph EndFrame window,
//                     whatever tick groups ran this frame
//    Setup stage      USceneGraphTransformPublicationProcessor  UMassSetupRenderStateProcessor                 UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor
//                       queued poses -> FTransformFragment        derived render-state fragments land at the      batches new candidates, re-batches a re-keyed instance
//                       raises TransformChanged                   stage-end command flush
//                       render offsets -> FMassRenderOffsetFragment
//                       raises RenderTransformChanged
//    Apply stage                                                UMassRenderStateDirtyUpdateProcessor            UMassDirtyRenderISMInstanceProcessor
//                                                                 moves the proxy in place, rebuilds it on       same mirror sign: slot rewritten in place
//                                                                 the other changes                               flipped sign: re-keyed, re-batched at the next pass
//                                                               UMassCreateRenderStateProcessor
//                                                                 builds missing proxies
//                     render N                                  drawn at the frame N pose                       drawn at the frame N pose, a flipped one a frame late
//
// SceneGraph's EndFrame graph runs from the pre-send delegate, ahead of the Mass end-of-frame pass, so late poses are drawn in the frame too.
// The end-of-frame pass is not a tick group, so the same holds for a paused world and a LEVELTICK_TimeOnly one (the non-realtime editor).
namespace SceneGraphMassTests::FrameLatency
{

using SceneGraphTestFixtures::FScopedBoolCVar;
using SceneGraphTestFixtures::FSceneGraphGameWorldFixture;
using SceneGraphTestFixtures::WorldTestFlags;

// Enough for the Setup stage to add the render state and the Apply stage to build the proxy.
constexpr int32 MaxRenderStateSetupTicks = 4;

// Far from the spawn pose, so a stale drawn pose cannot match it by coincidence.
static const FTransform MovedTransform{FQuat::Identity, FVector(2500.0, -1800.0, 420.0)};

// Frames to keep ticking after the move before reporting the drawn pose as lost rather than late.
constexpr int32 MaxLatencyFrames = 4;

// The latency every scenario expects: the pose is drawn in the frame it was simulated.
constexpr int32 SameFrameLatency = 0;

// The delta time of one test frame, for the execution manager and the world tick alike.
constexpr float FrameDeltaTime = 0.01f;

/**
 * One engine frame for the test world, in the engine loop's order.
 * FExecutionManager::Execute, which UExecutionSubsystem binds to FCoreDelegates::OnBeginFrame, commits registered nodes and runs the stand-alone graphs.
 * The world tick then runs the SceneGraph phases through their tick functions, and the end-of-frame updates run the EndFrame phase.
 * Inside one automation step no engine frame passes, so TickTestWorld alone runs no SceneGraph node.
 */
static void TickFrame(FSceneGraphGameWorldFixture& Fixture, const ELevelTick TickType = LEVELTICK_All)
{
	FExecutionManager::Get().Execute(FrameDeltaTime);
	if (TickType == LEVELTICK_All)
	{
		Fixture.WorldWrapper.TickTestWorld(FrameDeltaTime);
	}
	else
	{
		// The editor's non-realtime frame: the world ticks, but no tick group runs.
		Fixture.WorldWrapper.GetTestWorld()->Tick(TickType, FrameDeltaTime);
	}
	// The end-of-frame updates: the Mass end-of-frame pass at the world's end-of-frame point, ahead of the component updates.
	Fixture.WorldWrapper.GetTestWorld()->SendAllEndOfFrameUpdates();
}

/**
 * Frames until the mesh child carries its Mass render-state fragment, at most MaxRenderStateSetupTicks of them.
 * Returns nullptr when it never came.
 */
static const FMassRenderPrimitiveFragment* TickUntilRenderPrimitive(FSceneGraphGameWorldFixture& Fixture, TNotNull<const verse::entity*> Child, const ELevelTick TickType = LEVELTICK_All)
{
	const FMassRenderPrimitiveFragment* RenderPrimitiveFragment = nullptr;
	for (int32 TickIndex = 0; TickIndex < MaxRenderStateSetupTicks && !RenderPrimitiveFragment; ++TickIndex)
	{
		TickFrame(Fixture, TickType);
		RenderPrimitiveFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderPrimitiveFragment>();
	}
	return RenderPrimitiveFragment;
}

/**
 * Frames after the move's own frame until DrawnOrigin reports the expected origin.
 * 0 is the same frame, INDEX_NONE is never within MaxLatencyFrames.
 */
static int32 MeasureLatencyFrames(FSceneGraphGameWorldFixture& Fixture
	, const FVector& ExpectedOrigin
	, TFunctionRef<FVector()> DrawnOrigin
	, const ELevelTick TickType = LEVELTICK_All)
{
	for (int32 LatencyFrames = 0; LatencyFrames <= MaxLatencyFrames; ++LatencyFrames)
	{
		if (LatencyFrames > 0)
		{
			TickFrame(Fixture, TickType);
		}
		if (DrawnOrigin().Equals(ExpectedOrigin))
		{
			return LatencyFrames;
		}
	}
	return INDEX_NONE;
}

/**
 * Moves an entity from a TG_EndPhysics tick function on its first tick only, where the physics scene's post tick publishes simulated body poses.
 * A plain tick function rather than an EndPhysics execution phase node: it joins the level's tick groups at the next frame start.
 * The scenario therefore does not depend on when the execution graph picks up a node registered mid-frame.
 * Unregisters on destruction.
 */
struct FScopedEndPhysicsMove final : public FTickFunction
{
	FScopedEndPhysicsMove(TNotNull<UWorld*> World, TNotNull<verse::transform_component*> InTransformComponent, const FTransform& InTransform)
		: TransformComponent(InTransformComponent)
		, Transform(InTransform)
	{
		TickGroup = TG_EndPhysics;
		bCanEverTick = true;
		bStartWithTickEnabled = true;
		if (World->PersistentLevel)
		{
			RegisterTickFunction(World->PersistentLevel);
		}
	}

	virtual ~FScopedEndPhysicsMove() override
	{
		if (IsTickFunctionRegistered())
		{
			UnRegisterTickFunction();
		}
	}

	virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override
	{
		++ExecutionCount;
		if (bArmed && TransformComponent.IsValid())
		{
			bArmed = false;
			TransformComponent->SetGlobalFTransform(Transform);
		}
	}

	virtual FString DiagnosticMessage() override
	{
		return TEXT("SceneGraphMassTests::FrameLatency::FScopedEndPhysicsMove");
	}

	bool HasMoved() const
	{
		return !bArmed;
	}

	TWeakObjectPtr<verse::transform_component> TransformComponent;
	FTransform Transform;
	int32 ExecutionCount = 0;
	bool bArmed = true;
};

/**
 * Moves an entity once from a function node in the world's EndFrame execution phase.
 * That phase runs from the pre-send delegate, ahead of the Mass end-of-frame pass, where the transform computation propagates the frame's late animation poses.
 * The node shares its state with this scope, so a node that outlives it by a pending removal touches nothing on the stack.
 * Unregisters on destruction.
 */
struct FScopedEndFrameMove final
{
	struct FState
	{
		TWeakObjectPtr<verse::transform_component> TransformComponent;
		FTransform Transform;
		bool bArmed = true;
	};

	FScopedEndFrameMove(TNotNull<UWorldExecutionSubsystem*> ExecutionSubsystem, TNotNull<verse::transform_component*> InTransformComponent, const FTransform& InTransform)
		: State(MakeShared<FState>())
	{
		State->TransformComponent = InTransformComponent;
		State->Transform = InTransform;
		Connector = ExecutionSubsystem->GetEndFrame()->RegisterFunction(FName(TEXT("SceneGraphMassTests_FrameLatency_EndFrameMove")), [SharedState = State](float)
			{
				if (SharedState->bArmed && SharedState->TransformComponent.IsValid())
				{
					SharedState->bArmed = false;
					SharedState->TransformComponent->SetGlobalFTransform(SharedState->Transform);
				}
			});
	}

	~FScopedEndFrameMove()
	{
		FExecutionManager::Get().Unregister(Connector);
	}

	bool HasMoved() const
	{
		return !State->bArmed;
	}

	TSharedRef<FState> State;
	FUpdateConnector Connector;
};

//-----------------------------------------------------------------------------
// On the Mass path the drawn pose is the render primitive's world bounds, refreshed by the render-state update from FTransformFragment.
// The pose written during EndPhysics must reach those bounds before the frame ends.
// The measured frame count tells a late pose from a lost one.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassFrameLatencyMassMeshTest, TEST_NAME_ROOT ".MassMeshDrawsPostPhysicsMoveSameFrame", WorldTestFlags)
bool FSceneGraphMassFrameLatencyMassMeshTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	// The per-mesh primitive path.
	// Auto-ISM draws from the group's instance slots instead.
	const FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};
	FSceneGraphGameWorldFixture Fixture;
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
	UTEST_TRUE(TEXT("Adding the mesh child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const FMassRenderPrimitiveFragment* RenderPrimitiveFragment = TickUntilRenderPrimitive(Fixture, Child);
	UTEST_NOT_NULL(TEXT("The mesh gets a Mass render state on the per-mesh path"), RenderPrimitiveFragment);
	const FBoxSphereBounds ExpectedWorldBounds = RenderPrimitiveFragment->LocalBounds.TransformBy(MovedTransform);

	verse::transform_component* TransformComponent = Child->GetComponentByType<verse::transform_component>();
	UTEST_NOT_NULL(TEXT("The mesh child has a transform component"), TransformComponent);
	FScopedEndPhysicsMove Move(Fixture.WorldWrapper.GetTestWorld(), TransformComponent, MovedTransform);
	UTEST_TRUE(TEXT("The move is registered in the EndPhysics tick group"), Move.IsTickFunctionRegistered());

	TickFrame(Fixture);
	UTEST_TRUE(FString::Printf(TEXT("The EndPhysics move ran during the tick (%d executions)"), Move.ExecutionCount), Move.HasMoved());
	UTEST_TRUE(TEXT("The simulated pose is the moved one"), MeshComponent->GetTransform().Equals(MovedTransform));

	const int32 LatencyFrames = MeasureLatencyFrames(Fixture, ExpectedWorldBounds.Origin, [Child]()
		{
			return UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds.Origin;
		});
	const FMassEntityView FinalView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	TestEqual(FString::Printf(TEXT("Frames between the EndPhysics move and its drawn pose (INDEX_NONE: not within %d frames; drawn at %s, simulated at %s, ")
			TEXT("FTransformFragment at %s)")
		, MaxLatencyFrames
		, *FinalView.GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds.Origin.ToString()
		, *ExpectedWorldBounds.Origin.ToString()
		, *FinalView.GetFragmentData<FTransformFragment>().GetTransform().GetLocation().ToString())
		, LatencyFrames
		, SameFrameLatency);

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

//-----------------------------------------------------------------------------
// The proxy implementation is the reference.
// Its end-of-frame update consumes the transform change raised during EndPhysics in the same frame.
// Its bounds only move with a created proxy, so a process that cannot render has nothing to compare and reports the scenario as skipped.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassFrameLatencyProxyMeshTest, TEST_NAME_ROOT ".ProxyMeshDrawsPostPhysicsMoveSameFrame", WorldTestFlags)
bool FSceneGraphMassFrameLatencyProxyMeshTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: the proxy implementation creates no proxy in a process that cannot render, so its drawn pose never moves"));
		return true;
	}

	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar DisableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, false};
	FSceneGraphGameWorldFixture Fixture;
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
	UTEST_TRUE(TEXT("Adding the mesh child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const FMeshEntityComponentImpl* ProxyImpl = MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>();
	UTEST_NOT_NULL(TEXT("With Mass rendering off the mesh takes the proxy implementation"), ProxyImpl);
	// Through the interfaces: the implementation keeps its overrides non-public.
	const IPrimitiveComponent* Primitive = ProxyImpl;
	const FMeshEntityComponentBaseImpl* BaseImpl = ProxyImpl;
	for (int32 TickIndex = 0; TickIndex < MaxRenderStateSetupTicks && !Primitive->IsRenderStateCreated(); ++TickIndex)
	{
		TickFrame(Fixture);
	}
	UTEST_TRUE(TEXT("The proxy implementation creates its render state"), Primitive->IsRenderStateCreated());
	const FBoxSphereBounds ExpectedWorldBounds = BaseImpl->GetLocalBounds().TransformBy(MovedTransform);

	verse::transform_component* TransformComponent = Child->GetComponentByType<verse::transform_component>();
	UTEST_NOT_NULL(TEXT("The mesh child has a transform component"), TransformComponent);
	FScopedEndPhysicsMove Move(Fixture.WorldWrapper.GetTestWorld(), TransformComponent, MovedTransform);
	UTEST_TRUE(TEXT("The move is registered in the EndPhysics tick group"), Move.IsTickFunctionRegistered());

	TickFrame(Fixture);
	UTEST_TRUE(FString::Printf(TEXT("The EndPhysics move ran during the tick (%d executions)"), Move.ExecutionCount), Move.HasMoved());

	const int32 LatencyFrames = MeasureLatencyFrames(Fixture, ExpectedWorldBounds.Origin, [Primitive]()
		{
			return Primitive->GetBounds().Origin;
		});
	TestEqual(FString::Printf(TEXT("Frames between the EndPhysics move and its drawn pose (INDEX_NONE: not within %d frames; drawn at %s, simulated at %s)")
		, MaxLatencyFrames
		, *Primitive->GetBounds().Origin.ToString()
		, *ExpectedWorldBounds.Origin.ToString())
		, LatencyFrames
		, SameFrameLatency);

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

//-----------------------------------------------------------------------------
// On the auto-ISM path the drawn pose is the instance's slot in its group, rewritten in place by the TransformChanged fast path.
// The slot is CPU-side group data, so this scenario needs no proxy and runs in a process that cannot render.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassFrameLatencyISMInstanceTest, TEST_NAME_ROOT ".ISMInstanceDrawsPostPhysicsMoveSameFrame", WorldTestFlags)
bool FSceneGraphMassFrameLatencyISMInstanceTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true};
	const FScopedBoolCVar EnableUsageFlagRequirement{TEXT("mass.rendering.ISMRequireMaterialUsageFlags"), true};
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};
	FSceneGraphGameWorldFixture Fixture;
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
	UTEST_TRUE(TEXT("Adding the mesh child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	// The engine cube's default material lacks the ISM usage flag, which would opt the mesh out of batching.
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
	verse::material* Wrapper = NewObject<verse::material>(Material, NAME_None, RF_Transient);
	Wrapper->SetAssetPath(Material->GetPathName());
	MeshComponent->SetMaterial(Wrapper, 0);

	// The slot the instance is drawn from, or NotBatched while the instance is not linked into a group.
	const FVector NotBatched(UE_BIG_NUMBER);
	const auto DrawnSlotOrigin = [&Fixture, Child, NotBatched]() -> FVector
		{
			const FMatrix* Slot = FindInstanceSlotMatrix(Fixture, Child);
			return Slot != nullptr ? Slot->GetOrigin() : NotBatched;
		};

	bool bBatched = false;
	for (int32 TickIndex = 0; TickIndex < MaxRenderStateSetupTicks && !bBatched; ++TickIndex)
	{
		TickFrame(Fixture);
		bBatched = !DrawnSlotOrigin().Equals(NotBatched);
	}
	UTEST_TRUE(TEXT("The mesh batches into an auto-ISM group"), bBatched);

	verse::transform_component* TransformComponent = Child->GetComponentByType<verse::transform_component>();
	UTEST_NOT_NULL(TEXT("The mesh child has a transform component"), TransformComponent);
	FScopedEndPhysicsMove Move(Fixture.WorldWrapper.GetTestWorld(), TransformComponent, MovedTransform);
	UTEST_TRUE(TEXT("The move is registered in the EndPhysics tick group"), Move.IsTickFunctionRegistered());

	TickFrame(Fixture);
	UTEST_TRUE(FString::Printf(TEXT("The EndPhysics move ran during the tick (%d executions)"), Move.ExecutionCount), Move.HasMoved());

	const int32 LatencyFrames = MeasureLatencyFrames(Fixture, MovedTransform.GetLocation(), DrawnSlotOrigin);
	TestEqual(FString::Printf(TEXT("Frames between the EndPhysics move and its drawn slot (INDEX_NONE: not within %d frames; slot at %s, simulated at %s)")
		, MaxLatencyFrames
		, *DrawnSlotOrigin().ToString()
		, *MovedTransform.GetLocation().ToString())
		, LatencyFrames
		, SameFrameLatency);

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

//-----------------------------------------------------------------------------
// SceneGraph's EndFrame execution phase runs from the pre-send delegate, where the transform computation propagates late animation poses.
// A pose written there must be drawn in that frame too.
// The proxy implementation gets that from the engine, whose EndFrame nodes dirty its render state ahead of the same pre-send's component updates.
// The Mass path gets that from the end-of-frame pass, which runs from the world's end-of-frame point after the pre-send listeners and so after the EndFrame graph.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassFrameLatencyEndFrameMoveTest, TEST_NAME_ROOT ".MassMeshDrawsEndFrameMoveSameFrame", WorldTestFlags)
bool FSceneGraphMassFrameLatencyEndFrameMoveTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};
	FSceneGraphGameWorldFixture Fixture;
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
	UTEST_TRUE(TEXT("Adding the mesh child to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const FMassRenderPrimitiveFragment* RenderPrimitiveFragment = TickUntilRenderPrimitive(Fixture, Child);
	UTEST_NOT_NULL(TEXT("The mesh gets a Mass render state on the per-mesh path"), RenderPrimitiveFragment);
	const FBoxSphereBounds ExpectedWorldBounds = RenderPrimitiveFragment->LocalBounds.TransformBy(MovedTransform);

	verse::transform_component* TransformComponent = Child->GetComponentByType<verse::transform_component>();
	UTEST_NOT_NULL(TEXT("The mesh child has a transform component"), TransformComponent);
	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UWorldExecutionSubsystem* ExecutionSubsystem = World->GetSubsystem<UWorldExecutionSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has an execution subsystem"), ExecutionSubsystem);
	FScopedEndFrameMove Move(ExecutionSubsystem, TransformComponent, MovedTransform);

	// The move's frame, step by step: the node must run from the end-of-frame updates, not from the frame start or the tick.
	FExecutionManager::Get().Execute(FrameDeltaTime);
	Fixture.WorldWrapper.TickTestWorld(FrameDeltaTime);
	UTEST_FALSE(TEXT("The EndFrame move has not run before the end-of-frame updates"), Move.HasMoved());
	World->SendAllEndOfFrameUpdates();
	UTEST_TRUE(TEXT("The EndFrame move ran from the end-of-frame updates"), Move.HasMoved());
	UTEST_TRUE(TEXT("The simulated pose is the moved one"), MeshComponent->GetTransform().Equals(MovedTransform));

	const int32 LatencyFrames = MeasureLatencyFrames(Fixture, ExpectedWorldBounds.Origin, [Child]()
		{
			return UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds.Origin;
		});
	const FMassEntityView FinalView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	TestEqual(FString::Printf(TEXT("Frames between the EndFrame move and its drawn pose (INDEX_NONE: not within %d frames; drawn at %s, moved to %s, ")
			TEXT("FTransformFragment at %s)")
		, MaxLatencyFrames
		, *FinalView.GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds.Origin.ToString()
		, *ExpectedWorldBounds.Origin.ToString()
		, *FinalView.GetFragmentData<FTransformFragment>().GetTransform().GetLocation().ToString())
		, LatencyFrames
		, SameFrameLatency);

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

//-----------------------------------------------------------------------------
// The end-of-frame pass is not a tick group: a world that runs none still presents.
// Both scenarios build the render state and apply a direct move, an editor edit or a Verse call, with no simulation phase running.
// The paused one pauses through a pauser player state, the other ticks LEVELTICK_TimeOnly, the editor's tick type when no viewport is realtime.
//-----------------------------------------------------------------------------
static bool RunNoTickGroupScenario(FAutomationTestBase& Test, const ELevelTick TickType, const bool bPauseWorld)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	const FScopedBoolCVar DisableAutoISM{UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, false};
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(Test))
	{
		return false;
	}
	if (!Fixture.WorldWrapper.BeginPlayInTestWorld())
	{
		Test.AddError(TEXT("The test world failed to begin play"));
		return false;
	}
	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	// Paused the way UGameplayStatics::SetGamePaused pauses: a pauser player state on the world settings.
	// Set before the first frame, so neither the Setup stage nor the Apply stage gets a tick group to run in.
	if (bPauseWorld)
	{
		APlayerState* Pauser = World->SpawnActor<APlayerState>();
		if (!Pauser)
		{
			Test.AddError(TEXT("Spawning the pauser player state failed"));
			return false;
		}
		World->GetWorldSettings()->SetPauserPlayerState(Pauser);
		if (!World->IsPaused())
		{
			Test.AddError(TEXT("The pauser player state did not pause the test world"));
			return false;
		}
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(Test, Child);
	if (!MeshComponent)
	{
		return false;
	}
	if (!Fixture.RootEntity->AddEntitiesNative({ Child }))
	{
		Test.AddError(TEXT("Adding the mesh child to the scene failed"));
		return false;
	}

	const FMassRenderPrimitiveFragment* RenderPrimitiveFragment = TickUntilRenderPrimitive(Fixture, Child, TickType);
	if (!RenderPrimitiveFragment)
	{
		Test.AddError(TEXT("The mesh got no Mass render state with no tick group running: the end-of-frame pass did not run the Setup and Apply stages"));
		return false;
	}
	const FBoxSphereBounds ExpectedWorldBounds = RenderPrimitiveFragment->LocalBounds.TransformBy(MovedTransform);

	verse::transform_component* TransformComponent = Child->GetComponentByType<verse::transform_component>();
	if (!TransformComponent)
	{
		Test.AddError(TEXT("The mesh child has no transform component"));
		return false;
	}
	// The move a tick group never carries: written between frames, published by the Setup stage's publication processor at the next end-of-frame pass.
	TransformComponent->SetGlobalFTransform(MovedTransform);
	TickFrame(Fixture, TickType);

	const int32 LatencyFrames = MeasureLatencyFrames(Fixture, ExpectedWorldBounds.Origin, [Child]()
		{
			return UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds.Origin;
		}, TickType);
	const FMassEntityView FinalView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	Test.TestEqual(FString::Printf(TEXT("Frames between the move and its drawn pose with no tick group running (INDEX_NONE: not within %d frames; drawn at %s, ")
			TEXT("moved to %s, FTransformFragment at %s)")
		, MaxLatencyFrames
		, *FinalView.GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds.Origin.ToString()
		, *ExpectedWorldBounds.Origin.ToString()
		, *FinalView.GetFragmentData<FTransformFragment>().GetTransform().GetLocation().ToString())
		, LatencyFrames
		, SameFrameLatency);

	if (bPauseWorld)
	{
		World->GetWorldSettings()->SetPauserPlayerState(nullptr);
	}
	if (!Child->RemoveFromParentNative())
	{
		Test.AddError(TEXT("Removing the entity from the scene failed"));
		return false;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassFrameLatencyPausedWorldTest, TEST_NAME_ROOT ".MassMeshDrawsMoveInPausedWorldSameFrame", WorldTestFlags)
bool FSceneGraphMassFrameLatencyPausedWorldTest::RunTest(const FString& Parameters)
{
	return RunNoTickGroupScenario(*this, LEVELTICK_All, /*bPauseWorld*/true);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassFrameLatencyTimeOnlyTickTest, TEST_NAME_ROOT ".MassMeshDrawsMoveUnderTimeOnlyTickSameFrame", WorldTestFlags)
bool FSceneGraphMassFrameLatencyTimeOnlyTickTest::RunTest(const FString& Parameters)
{
	return RunNoTickGroupScenario(*this, LEVELTICK_TimeOnly, /*bPauseWorld*/false);
}

} // namespace SceneGraphMassTests::FrameLatency

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
