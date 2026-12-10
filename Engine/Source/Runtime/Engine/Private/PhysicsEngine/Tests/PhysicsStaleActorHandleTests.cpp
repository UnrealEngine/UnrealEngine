// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Tests/EnsureScope.h"

namespace UE::Physics::Private::StaleActorHandleTests
{
	void TickPhysicsScene(FPhysScene& PhysScene)
	{
		constexpr float FrameDeltaSeconds = 1.0f / 30.0f;
		const FVector Gravity(0, 0, -980);
		PhysScene.SetUpForFrame(&Gravity, FrameDeltaSeconds, /*InMinPhysicsDeltaTime*/ 0.0f, /*InMaxPhysicsDeltaTime*/ FrameDeltaSeconds, /*InMaxSubstepDeltaTime*/ FrameDeltaSeconds, /*InMaxSubsteps*/ 1, /*bSubstepping*/ false);
		PhysScene.StartFrame();
		PhysScene.WaitPhysScenes();
		PhysScene.EndFrame();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhysicsStaleActorHandleFilterUpdateTest, "System.Physics.BodyInstance.RecreatedDuringFilterUpdate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPhysicsStaleActorHandleFilterUpdateTest::RunTest(const FString& Parameters)
{
	// UE-396557: recreates a body while FBodyInstance::UpdatePhysicsFilterData is running for it. Expects
	// UpdatePhysicsFilterData not to use the old body's handle after the body was released. Before the fix it did: it put
	// the released body back into the acceleration structure, where the physics thread later read it after freeing it.
	// The physics solver reports that use with an ensure, so the test expects no ensure.
	// This test relies on that ensure: FPhysicsSolverBase::UpdateParticleInAccelerationStructure_External ensures when an
	// acceleration structure operation arrives for a particle that was deleted earlier in the same frame. If that ensure is
	// removed or turned into a log, this test no longer detects the stale handle.
	using namespace UE::Physics::Private::StaleActorHandleTests;

	// ---------------------------------------------------------------------------------------------------------------
	// Arrange: a game world with a movable cube whose body simulates, and a hook that recreates that body in the middle
	// of the next mass update.
	// ---------------------------------------------------------------------------------------------------------------
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false);
	FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
	WorldContext.SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld*/ false);
	};
	FPhysScene* PhysScene = World->GetPhysicsScene();
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	UStaticMeshComponent* Component = Actor ? Actor->GetStaticMeshComponent() : nullptr;
	if (!TestNotNull(TEXT("Physics scene"), PhysScene) || !TestNotNull(TEXT("Cube mesh"), Mesh) || !TestNotNull(TEXT("Static mesh component"), Component))
	{
		return false;
	}
	// The body starts with explicit simulation collision and is later switched to OverlapAll, which is query only. That
	// turns the shapes from simulation to query only, which makes UpdatePhysicsFilterData update the mass. Profile
	// contents are project configuration (Fortnite, for example, makes BlockAll query only), so check OverlapAll really
	// is query only.
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetStaticMesh(Mesh);
	Component->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Component->SetCollisionResponseToAllChannels(ECR_Block);
	const FName QueryOnlyProfileName = UCollisionProfile::OverlapAll_ProfileName;
	FCollisionResponseTemplate QueryOnlyProfile;
	if (!TestTrue(TEXT("The OverlapAll collision profile exists"), UCollisionProfile::Get()->GetProfileTemplate(QueryOnlyProfileName, QueryOnlyProfile))
		|| !TestTrue(TEXT("The OverlapAll collision profile is query only"), QueryOnlyProfile.CollisionEnabled == ECollisionEnabled::QueryOnly))
	{
		return false;
	}
	TickPhysicsScene(*PhysScene);
	FBodyInstance* BodyInstance = Component->GetBodyInstance();
	const FPhysicsActorHandle OldHandle = BodyInstance ? BodyInstance->GetPhysicsActor() : nullptr;
	if (!TestNotNull(TEXT("Physics actor"), OldHandle))
	{
		return false;
	}
	// This delegate only provides the moment of the recreation; the test does not care about mass. In the field the body
	// was recreated during UpdateMassProperties because resolving the physical material waited for an in-flight static
	// mesh build, whose PostStaticMeshCompilation recreates the physics state of every component using the mesh. Making an
	// asset build finish at that exact point is not practical in a test, so the body is recreated from
	// OnRecalculatedMassProperties instead, which UpdateMassProperties broadcasts (at its end, rather than at the
	// material lookup). From UpdatePhysicsFilterData's point of view both swap the body under it in the same way.
	// bRecreated is checked below: if the broadcast stops happening here, the test fails instead of passing silently.
	bool bRecreated = false;
	const FDelegateHandle DelegateHandle = BodyInstance->OnRecalculatedMassProperties().AddLambda(
		[Component, &bRecreated](FBodyInstance*)
		{
			if (!bRecreated)
			{
				bRecreated = true;
				Component->RecreatePhysicsState();
			}
		});

	// ---------------------------------------------------------------------------------------------------------------
	// Act: switch to the query only profile, so UpdatePhysicsFilterData updates the mass and the hook above recreates the
	// body during that update, while capturing ensures. Ensures report once per call site per session, so they are
	// re-armed first: otherwise an ensure that fired earlier in the session would not be seen here.
	// ---------------------------------------------------------------------------------------------------------------
	ResetEnsureState();
	int32 EnsureCount = 0;
	{
		FEnsureScope EnsureScope;
		Component->SetCollisionProfileName(QueryOnlyProfileName);
		EnsureCount = EnsureScope.GetCount();
	}
	BodyInstance->OnRecalculatedMassProperties().Remove(DelegateHandle);
	const FPhysicsActorHandle NewHandle = BodyInstance->GetPhysicsActor();

	// ---------------------------------------------------------------------------------------------------------------
	// Assert
	// ---------------------------------------------------------------------------------------------------------------
	TestTrue(TEXT("The body was recreated during the filter update (test setup)"), bRecreated);
	TestTrue(TEXT("A new physics actor was created"), NewHandle != nullptr && NewHandle != OldHandle);
	TestEqual(TEXT("No ensure fired: the released body's handle was not used"), EnsureCount, 0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
