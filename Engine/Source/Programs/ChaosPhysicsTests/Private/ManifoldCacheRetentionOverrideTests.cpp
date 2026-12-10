// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Chaos/Collision/PBDCollisionConstraint.h"
#include "Chaos/Core.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/PBDCollisionConstraints.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/ShapeInstance.h"
#include "ChaosTestHarness.h"
#include "ChaosTestScene.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopedCVar.h"
#include "PBDRigidsSolver.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"

namespace Chaos::Tests
{
	// The retention override is game-thread shape state. It reaches the physics thread with the shape's other collision data, and
	// a later push of an unrelated collision-data change carries it again, so every constraint created after either push latches it.
	TEST_CASE("ManifoldCache - Retention override set on the game thread survives a collision data push", "[Chaos][Collision][ManifoldCache][unit]")
	{
		using namespace Chaos::LowLevelTest;

		FScopedCVar<bool> EnabledScope(TEXT("p.Chaos.Collision.ManifoldCache.Enabled"), true);

		// A 50 cm sphere sunk 1 cm into the top face of a kinematic box. Without an override the sphere contributes
		// 0.02 x 86.6 = 1.73 cm and the box 0.02 x 708.9 = 14.18 cm to the pair threshold, so the threshold equals the
		// override only when the override is honoured.
		const FReal SphereRadius = 50.0;
		const FVector3d SpherePosition(0, 0, 49);
		const FRealSingle Override = 6.5f;
		const FRealSingle Tolerance = UE_KINDA_SMALL_NUMBER;

		FChaosTestScene Scene;
		Scene.SetGravity(FVector3d(0));
		Scene.AddKinematicBox(TEXT("Floor"), FTransform3d(FVector3d(0, 0, -50)), FVector3d(500, 500, 50));
		FSingleParticlePhysicsProxy* SphereProxy = Scene.AddDynamicSphere(TEXT("Sphere"), FTransform3d(SpherePosition), SphereRadius);
		const FPBDCollisionConstraints& Collisions = Scene.GetSolver()->GetEvolution()->GetCollisionConstraints();

		const auto ResetSphere = [SphereProxy, &SpherePosition]()
		{
			SphereProxy->GetGameThreadAPI().SetX(SpherePosition);
			SphereProxy->GetGameThreadAPI().SetR(FRotation3::FromIdentity());
			SphereProxy->GetGameThreadAPI().SetV(FVec3(0));
			SphereProxy->GetGameThreadAPI().SetW(FVec3(0));
		};

		// Set through the FPerShapeData dispatcher, which is what the game-thread shape array exposes
		FPerShapeData* SphereShapeGT = SphereProxy->GetGameThreadAPI().ShapesArray()[0].Get();
		SphereShapeGT->SetManifoldCacheRetentionOverride(Override);
		CHECK(SphereShapeGT->GetManifoldCacheRetentionOverride() == Override);

		ResetSphere();
		Scene.TickSolver(1.0f / 60.0f);

		const FShapeInstance* SphereShapePT = SphereProxy->GetHandle_LowLevel()->ShapeInstances()[0].Get();
		CHECK(SphereShapePT->GetManifoldCacheRetentionOverride() == Override);
		REQUIRE(Collisions.NumConstraints() == 1);
		CHECK(Collisions.GetConstConstraint(0).GetUseManifoldCache());
		CHECK_THAT(Collisions.GetConstConstraint(0).GetManifoldCacheRetentionThreshold(), Catch::Matchers::WithinAbs(Override, Tolerance));
		CHECK(Collisions.GetConstConstraint(0).IsInitialContact());

		// An unrelated game-thread collision-data change pushes the whole collision data again, which destroys and
		// recreates the particle's constraints. The recreated constraint must latch the override from the pushed data.
		int32 Dummy = 0;
		SphereShapeGT->SetUserData(&Dummy);
		ResetSphere();
		Scene.TickSolver(1.0f / 60.0f);

		CHECK(SphereShapePT->GetManifoldCacheRetentionOverride() == Override);
		REQUIRE(Collisions.NumConstraints() == 1);
		// A constraint that had survived the push would not be an initial contact on its second tick
		CHECK(Collisions.GetConstConstraint(0).IsInitialContact());
		CHECK(Collisions.GetConstConstraint(0).GetUseManifoldCache());
		CHECK_THAT(Collisions.GetConstConstraint(0).GetManifoldCacheRetentionThreshold(), Catch::Matchers::WithinAbs(Override, Tolerance));
	}
}
