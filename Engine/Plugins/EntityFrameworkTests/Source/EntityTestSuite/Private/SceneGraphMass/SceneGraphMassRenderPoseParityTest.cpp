// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/LightComponent.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityView.h"
#include "MassEngineRenderPoseFragments.h"
#include "Net/ReplicatedMovementHandler.h"
#include "Origin.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "SphereLightEntityComponent.h"
#include "Templates/Function.h"
#include "TransformEntityComponent.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.RenderPoseParity"

/**
 * Plays one scripted sequence of frames twice, with the lights presented by their components and then through Mass.
 * After every frame each light must be where the movement handler draws its entity, and both runs must agree.
 * Through Mass the pose read is the render pose of the entity, which is what the light, mesh and sound processors read.
 */
namespace SceneGraphMassRenderPoseParityTests
{

using namespace SceneGraphTestFixtures;

/**
 * Draws every transform it is told about at Offset from where that transform is simulated.
 * A handler that fades a correction of an entity draws that entity and what follows it away the same way.
 */
class FFadeHandler final : public IReplicatedMovementHandler
{
public:
	explicit FFadeHandler(UWorld& InWorld)
		: World(InWorld)
	{
		World.SetReplicatedMovementHandler(this);
	}

	virtual ~FFadeHandler() override
	{
		World.ClearReplicatedMovementHandler(this);
	}

	virtual bool GetRenderTransform(const UObject* Replicated, FTransform& OutWorld) const override
	{
		for (const verse::transform_component* Transform : Faded)
		{
			if (Transform == Replicated)
			{
				OutWorld = Transform->GetGlobalFTransformUntracked();
				OutWorld.AddToTranslation(Offset);
				OutWorld.SetScale3D(OutWorld.GetScale3D() + ScaleOffset);
				return true;
			}
		}
		return false;
	}

	TArray<const verse::transform_component*> Faded;
	FVector Offset = FVector::ZeroVector;
	FVector ScaleOffset = FVector::ZeroVector;

private:
	UWorld& World;
};

/** Two chains of a parent and a child: the fades are on the first, the second is the one a fade does not reach. */
struct FParityScene
{
	verse::entity* Parent = nullptr;
	verse::entity* Child = nullptr;
	verse::entity* OtherParent = nullptr;
	verse::entity* OtherChild = nullptr;
	verse::transform_component* ParentTransform = nullptr;
	verse::transform_component* ChildTransform = nullptr;
	verse::transform_component* OtherParentTransform = nullptr;
	verse::transform_component* OtherChildTransform = nullptr;
	verse::sphere_light_component* ParentLight = nullptr;
	verse::sphere_light_component* ChildLight = nullptr;
	verse::sphere_light_component* OtherChildLight = nullptr;
};

/** What one frame of a scenario does before the world ticks. */
using FScenarioFrame = TFunction<void(FParityScene& Scene, FFadeHandler& Handler)>;

static const FVector ChildLocalLocation(40.0, 0.0, 0.0);
static const FVector OtherParentLocation(0.0, 200.0, 0.0);
static const FVector MoveLocation(30.0, 0.0, 0.0);

/** Starts or carries on a fade of the first chain, and raises the render signal a handler raises when it changes where it draws. */
static void FadeParent(FParityScene& Scene, FFadeHandler& Handler, const double Distance, const FVector& ScaleOffset = FVector::ZeroVector)
{
	Handler.Faded = {Scene.ParentTransform, Scene.ChildTransform};
	Handler.Offset = FVector(0.0, 0.0, Distance);
	Handler.ScaleOffset = ScaleOffset;
	Scene.ParentTransform->SignalRenderTransformChanged();
}

/** A pose as the messages of a scenario print it. */
static FString DescribePose(const FTransform& Pose)
{
	return FString::Printf(TEXT("%s scale %s"), *Pose.GetLocation().ToString(), *Pose.GetScale3D().ToString());
}

/**
 * Plays Frames in a new world and records where each light is after every frame.
 * Reports a light that is not where the handler draws its entity.
 */
static bool PlayScenario(FAutomationTestBase& Test, const bool bThroughMass, const TConstArrayView<FScenarioFrame> Frames, TArray<FTransform>& OutPoses)
{
	const TCHAR* Path = bThroughMass ? TEXT("through Mass") : TEXT("by its component");
	FScopedBoolCVar MassLights{UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName, bThroughMass};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(Test))
	{
		return false;
	}

	FParityScene Scene;
	Scene.ParentLight = Fixture.CreateDetachedChildWith<verse::sphere_light_component>(Test, Scene.Parent);
	Scene.ChildLight = Fixture.CreateDetachedChildWith<verse::sphere_light_component>(Test, Scene.Child);
	Scene.OtherParent = Fixture.CreateDetachedChild(Test);
	Scene.OtherChildLight = Fixture.CreateDetachedChildWith<verse::sphere_light_component>(Test, Scene.OtherChild);
	if (!Scene.ParentLight || !Scene.ChildLight || !Scene.OtherParent || !Scene.OtherChildLight)
	{
		return false;
	}
	if (!Test.TestTrue(TEXT("Adding the two parents succeeds"), Fixture.RootEntity->AddEntitiesNative({ Scene.Parent, Scene.OtherParent }))
		|| !Test.TestTrue(TEXT("Adding the child succeeds"), Scene.Parent->AddEntitiesNative({ Scene.Child }))
		|| !Test.TestTrue(TEXT("Adding the other child succeeds"), Scene.OtherParent->AddEntitiesNative({ Scene.OtherChild })))
	{
		return false;
	}
	Scene.ParentTransform = Scene.Parent->GetComponentByType<verse::transform_component>();
	Scene.ChildTransform = Scene.Child->GetComponentByType<verse::transform_component>();
	Scene.OtherParentTransform = Scene.OtherParent->GetComponentByType<verse::transform_component>();
	Scene.OtherChildTransform = Scene.OtherChild->GetComponentByType<verse::transform_component>();
	if (!Scene.ParentTransform || !Scene.ChildTransform || !Scene.OtherParentTransform || !Scene.OtherChildTransform)
	{
		Test.AddError(TEXT("Every entity of the scene has a transform"));
		return false;
	}

	struct FWatchedLight
	{
		const TCHAR* Name;
		const verse::entity* Entity;
		const verse::transform_component* Transform;
		const verse::sphere_light_component* Light;
	};
	const FWatchedLight WatchedLights[] =
		{
			{TEXT("Parent"), Scene.Parent, Scene.ParentTransform, Scene.ParentLight},
			{TEXT("Child"), Scene.Child, Scene.ChildTransform, Scene.ChildLight},
			{TEXT("Other child"), Scene.OtherChild, Scene.OtherChildTransform, Scene.OtherChildLight},
		};
	for (const FWatchedLight& Watched : WatchedLights)
	{
		if (!Test.TestEqual(FString::Printf(TEXT("The light on %s presents %s"), Watched.Name, Path), Watched.Light->PresentsThroughMass(), bThroughMass))
		{
			return false;
		}
	}

	// The handler is there from the start, as it is on a client, and draws nothing away until a frame says so.
	FFadeHandler Handler(*Fixture.WorldWrapper.GetTestWorld());
	Scene.ChildTransform->SetLocalFTransform(FTransform(ChildLocalLocation));
	Scene.OtherParentTransform->SetLocalFTransform(FTransform(OtherParentLocation));
	Scene.OtherChildTransform->SetLocalFTransform(FTransform(ChildLocalLocation));
	// The nodes registered at scene entry are placed in the graph by the first Execute: a signal raised before it waits a frame.
	Fixture.TickWorldAndSendEndOfFrameUpdates();

	bool bEveryLightIsWhereDrawn = true;
	for (int32 FrameIndex = 0; FrameIndex < Frames.Num(); ++FrameIndex)
	{
		Frames[FrameIndex](Scene, Handler);
		Fixture.TickWorldAndSendEndOfFrameUpdates();

		for (const FWatchedLight& Watched : WatchedLights)
		{
			FTransform DrawnPose;
			if (!Handler.GetRenderTransform(Watched.Transform, DrawnPose))
			{
				DrawnPose = Watched.Transform->GetGlobalFTransform();
			}

			FTransform LightPose;
			if (bThroughMass)
			{
				const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Watched.Entity);
				if (!View.IsValid() || View.GetFragmentDataPtr<FTransformFragment>() == nullptr)
				{
					Test.AddError(FString::Printf(TEXT("Frame %d: %s has a Mass entity with a simulated pose"), FrameIndex, Watched.Name));
					return false;
				}
				LightPose = UE::MassEngine::RenderPose::GetRenderTransform(View);
			}
			else
			{
				const ULightComponent* ProxyLightComponent = Watched.Light->GetProxyLightComponent();
				if (ProxyLightComponent == nullptr)
				{
					Test.AddError(FString::Printf(TEXT("Frame %d: the light on %s has a proxy light component"), FrameIndex, Watched.Name));
					return false;
				}
				LightPose = ProxyLightComponent->GetComponentTransform();
			}

			bEveryLightIsWhereDrawn &= Test.TestTrue(
				FString::Printf(TEXT("Frame %d: the light on %s, presented %s, is at %s where its entity is drawn at %s")
					, FrameIndex, Watched.Name, Path, *DescribePose(LightPose), *DescribePose(DrawnPose))
				, LightPose.Equals(DrawnPose));
			OutPoses.Add(LightPose);
		}
	}

	// Removed while the world still has its context, so no proxy actor is left to the world wrapper's teardown.
	return Test.TestTrue(TEXT("Removing the two chains from the scene succeeds"), Scene.Parent->RemoveFromParentNative() && Scene.OtherParent->RemoveFromParentNative())
		&& bEveryLightIsWhereDrawn;
}

/** Plays Frames by the components and through Mass, and expects the same light poses from both. */
static bool ExpectSamePoses(FAutomationTestBase& Test, const TConstArrayView<FScenarioFrame> Frames)
{
	TArray<FTransform> ComponentPoses;
	TArray<FTransform> MassPoses;
	const bool bComponentsFollow = PlayScenario(Test, /*bThroughMass*/ false, Frames, ComponentPoses);
	const bool bMassFollows = PlayScenario(Test, /*bThroughMass*/ true, Frames, MassPoses);
	if (!Test.TestEqual(TEXT("Both runs recorded as many poses"), ComponentPoses.Num(), MassPoses.Num()))
	{
		return false;
	}

	bool bSamePoses = true;
	for (int32 PoseIndex = 0; PoseIndex < MassPoses.Num(); ++PoseIndex)
	{
		bSamePoses &= Test.TestTrue(
			FString::Printf(TEXT("Pose %d is the same by the component (%s) and through Mass (%s)")
				, PoseIndex, *DescribePose(ComponentPoses[PoseIndex]), *DescribePose(MassPoses[PoseIndex]))
			, ComponentPoses[PoseIndex].Equals(MassPoses[PoseIndex]));
	}
	return bComponentsFollow && bMassFollows && bSamePoses;
}

} // namespace SceneGraphMassRenderPoseParityTests

//-----------------------------------------------------------------------------
// A fade starts on a parent, shrinks over the next frames and ends: the parent's light and its child's follow every step.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderPoseParityFadeTest, UE_TEST_NAME_ROOT ".FadeStartsAndRunsOut", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassRenderPoseParityFadeTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassRenderPoseParityTests;

	const FScenarioFrame Frames[] =
		{
			[](FParityScene& Scene, FFadeHandler& Handler) { FadeParent(Scene, Handler, 40.0); },
			[](FParityScene& Scene, FFadeHandler& Handler) { FadeParent(Scene, Handler, 30.0); },
			[](FParityScene& Scene, FFadeHandler& Handler) { FadeParent(Scene, Handler, 10.0); },
			[](FParityScene& Scene, FFadeHandler& Handler)
			{
				Handler.Faded.Reset();
				Scene.ParentTransform->SignalRenderTransformChanged();
			},
		};
	return ExpectSamePoses(*this, Frames);
}

//-----------------------------------------------------------------------------
// A fade of a scale starts on a parent with its fade of a position, carries on alone and ends: both lights take the drawn scale every step.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderPoseParityScaleFadeTest, UE_TEST_NAME_ROOT ".ScaleFadeStartsAndRunsOut", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassRenderPoseParityScaleFadeTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassRenderPoseParityTests;

	const FScenarioFrame Frames[] =
		{
			[](FParityScene& Scene, FFadeHandler& Handler) { FadeParent(Scene, Handler, 40.0, FVector(0.5)); },
			[](FParityScene& Scene, FFadeHandler& Handler) { FadeParent(Scene, Handler, 30.0, FVector(0.25)); },
			[](FParityScene& Scene, FFadeHandler& Handler) { FadeParent(Scene, Handler, 0.0, FVector(0.125)); },
			[](FParityScene& Scene, FFadeHandler& Handler)
			{
				Handler.Faded.Reset();
				Scene.ParentTransform->SignalRenderTransformChanged();
			},
		};
	return ExpectSamePoses(*this, Frames);
}

//-----------------------------------------------------------------------------
// The child is simulated at a scale of zero and drawn at another one: its light takes the drawn scale.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderPoseParityScaleFromZeroTest, UE_TEST_NAME_ROOT ".ScaleFadeFromZeroScale", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassRenderPoseParityScaleFromZeroTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassRenderPoseParityTests;

	const FScenarioFrame Frames[] =
		{
			[](FParityScene& Scene, FFadeHandler& Handler)
			{
				Scene.ChildTransform->SetLocalFTransform(FTransform(FQuat::Identity, ChildLocalLocation, FVector::ZeroVector));
			},
			[](FParityScene& Scene, FFadeHandler& Handler) { FadeParent(Scene, Handler, 40.0, FVector(0.5)); },
			[](FParityScene& Scene, FFadeHandler& Handler) { FadeParent(Scene, Handler, 20.0, FVector(0.25)); },
			[](FParityScene& Scene, FFadeHandler& Handler)
			{
				Handler.Faded.Reset();
				Scene.ParentTransform->SignalRenderTransformChanged();
			},
		};
	return ExpectSamePoses(*this, Frames);
}

//-----------------------------------------------------------------------------
// The parent moves in a frame its fade carries on: its child moves with it and is still drawn away.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderPoseParityMoveUnderFadeTest, UE_TEST_NAME_ROOT ".MoveUnderFadingParent", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassRenderPoseParityMoveUnderFadeTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassRenderPoseParityTests;

	const FScenarioFrame Frames[] =
		{
			[](FParityScene& Scene, FFadeHandler& Handler) { FadeParent(Scene, Handler, 40.0); },
			[](FParityScene& Scene, FFadeHandler& Handler)
			{
				FadeParent(Scene, Handler, 30.0);
				Scene.ParentTransform->SetLocalFTransform(FTransform(MoveLocation));
			},
			// The move alone, with the fade held: nothing raises a render signal in this frame.
			[](FParityScene& Scene, FFadeHandler& Handler) { Scene.ParentTransform->SetLocalFTransform(FTransform(MoveLocation * 2.0)); },
		};
	return ExpectSamePoses(*this, Frames);
}

//-----------------------------------------------------------------------------
// The other parent moves while the fade runs: its child moves with it and is drawn where it is simulated.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderPoseParityUnrelatedMoveTest, UE_TEST_NAME_ROOT ".UnrelatedMoveDuringFade", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassRenderPoseParityUnrelatedMoveTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassRenderPoseParityTests;

	const FScenarioFrame Frames[] =
		{
			[](FParityScene& Scene, FFadeHandler& Handler) { FadeParent(Scene, Handler, 40.0); },
			[](FParityScene& Scene, FFadeHandler& Handler)
			{
				FadeParent(Scene, Handler, 30.0);
				Scene.OtherParentTransform->SetLocalFTransform(FTransform(OtherParentLocation + MoveLocation));
			},
		};
	return ExpectSamePoses(*this, Frames);
}

//-----------------------------------------------------------------------------
// A parent moves and nothing fades anywhere: the lights are where their entities are simulated.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderPoseParityMoveTest, UE_TEST_NAME_ROOT ".MoveWithNoFade", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassRenderPoseParityMoveTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassRenderPoseParityTests;

	const FScenarioFrame Frames[] =
		{
			[](FParityScene& Scene, FFadeHandler& Handler) { Scene.ParentTransform->SetLocalFTransform(FTransform(MoveLocation)); },
		};
	return ExpectSamePoses(*this, Frames);
}

//-----------------------------------------------------------------------------
// The other child takes the fading parent as its origin: from that frame it is drawn away like what already follows that parent.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderPoseParityNewOriginTest, UE_TEST_NAME_ROOT ".NewOriginUnderFadingParent", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassRenderPoseParityNewOriginTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassRenderPoseParityTests;

	const FScenarioFrame Frames[] =
		{
			[](FParityScene& Scene, FFadeHandler& Handler) { FadeParent(Scene, Handler, 40.0); },
			[](FParityScene& Scene, FFadeHandler& Handler)
			{
				verse::entity_origin* Origin = NewObject<verse::entity_origin>(Scene.OtherChild);
				Origin->SetEntityNative(Scene.Parent);
				Scene.OtherChildTransform->SetOrigin(TInterfaceInstance<verse::origin>(Origin));
				Handler.Faded.Add(Scene.OtherChildTransform);
			},
		};
	return ExpectSamePoses(*this, Frames);
}

//-----------------------------------------------------------------------------
// The child goes from an origin at rest to the other parent, which fades and is simulated at the same place.
// Nothing moves and nothing signals, yet through Mass it is drawn away from that frame, like what already follows that parent.
// Through Mass only: a component is told at the next signal of the fade.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRenderPoseSamePlaceOriginTest, UE_TEST_NAME_ROOT ".OriginSwitchToFadingParentAtSamePlace"
	, SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphMassRenderPoseSamePlaceOriginTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphMassRenderPoseParityTests;

	const auto SetChildOrigin = [](FParityScene& Scene, verse::entity* OriginEntity)
	{
		verse::entity_origin* Origin = NewObject<verse::entity_origin>(Scene.Child);
		Origin->SetEntityNative(OriginEntity);
		Scene.ChildTransform->SetOrigin(TInterfaceInstance<verse::origin>(Origin));
	};
	const FScenarioFrame Frames[] =
		{
			[](FParityScene& Scene, FFadeHandler& Handler) { Scene.OtherParentTransform->SetLocalFTransform(Scene.ParentTransform->GetLocalFTransform()); },
			[SetChildOrigin](FParityScene& Scene, FFadeHandler& Handler) { SetChildOrigin(Scene, Scene.Parent); },
			[](FParityScene& Scene, FFadeHandler& Handler)
			{
				Handler.Faded = {Scene.OtherParentTransform, Scene.OtherChildTransform};
				Handler.Offset = FVector(0.0, 0.0, 40.0);
				Scene.OtherParentTransform->SignalRenderTransformChanged();
			},
			[SetChildOrigin](FParityScene& Scene, FFadeHandler& Handler)
			{
				SetChildOrigin(Scene, Scene.OtherParent);
				Handler.Faded.Add(Scene.ChildTransform);
			},
		};
	TArray<FTransform> MassPoses;
	return PlayScenario(*this, /*bThroughMass*/ true, Frames, MassPoses);
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
