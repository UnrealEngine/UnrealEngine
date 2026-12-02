// Copyright Epic Games, Inc. All Rights Reserved.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/ImplicitObject.h"
#include "Chaos/Sphere.h"
#include "ClothCollisionData.h"
#include "ClothCollisionPrim.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCollider.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"

namespace ChaosDeformableTests::Private
{
	using Chaos::Softs::FSolverVec3;

	// Sizes of the engine's /Engine/BasicShapes/Sphere and /Engine/BasicShapes/Plane, the shapes users drop into a level
	constexpr float ColliderTestRadius = 50.f;
	constexpr float ColliderTestCenterZ = -50.f;
	constexpr float ColliderTestPlaneSize = 100.f;
	// Long enough for an unobstructed cloth to fall into the sphere, short enough that it hasn't passed through it yet
	constexpr int32 ColliderTestNumFrames = 8;

	TArray<FFakeMeshLOD> MakeColliderTestLODs()
	{
		// Plane centered over the sphere, 10 cm above its top
		constexpr int32 NumCells = 10;
		constexpr float HalfSize = 0.5f * ColliderTestPlaneSize;
		TArray<FFakeMeshLOD> LODs;
		LODs.Add(MakeGridLOD(NumCells + 1, NumCells + 1, ColliderTestPlaneSize / NumCells, FVector3f(-HalfSize, -HalfSize, 10.f)));
		return LODs;
	}

	/** Cloth built with an explicit collider list (the scene's AddCloth passes none); declare it before the scene and after its colliders. */
	struct FColliderTestCloth
	{
		explicit FColliderTestCloth(TArray<Chaos::FDeformableSimulationCollider*>&& Colliders)
			: Mesh(MakeColliderTestLODs())
			, Config(TArray<TSharedPtr<const FManagedArrayCollection>>({ MakeClothPropertyCollection() }))
			, Cloth(&Config, &Mesh, MoveTemp(Colliders), /*InGroupId =*/ 0)
		{
		}

		FFakeSimulationMesh Mesh;
		Chaos::FDeformableSimulationConfig Config;
		Chaos::FDeformableSimulationCloth Cloth;
	};

	float GetColliderTestMinDistance(TConstArrayView<FSolverVec3> Positions)
	{
		float MinDistance = TNumericLimits<float>::Max();
		for (const FSolverVec3& Position : Positions)
		{
			MinDistance = FMath::Min(MinDistance, (Position - FSolverVec3(0.f, 0.f, ColliderTestCenterZ)).Size());
		}
		return MinDistance;
	}
}

// Test: FDeformableSimulationCollider (TSimulationCollider over the unified solver) with external collision data
// Setup: No physics asset, one external basic-shape sphere without a bone; a basic-shape plane cloth dropped onto it for 8 frames, baseline without the collider
// Verify: The sphere center and radius live in the geometry and the boneless collision particle stays at identity; no cloth particle ends inside the sphere, while the baseline cloth does
TEST_CASE("DeformableSimulationCollider", "[ChaosDeformable][Collision][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::FSimulationColliderBase;

	FClothCollisionData CollisionData;
	CollisionData.Spheres.Emplace(ColliderTestRadius, FVector(0., 0., (double)ColliderTestCenterZ), INDEX_NONE);

	SECTION("SphereStopsFallingCloth")
	{
		Chaos::FDeformableSimulationCollider Collider(/*InPhysicsAsset =*/ nullptr, /*InReferenceSkeleton =*/ nullptr);
		Collider.SetCollisionData(&CollisionData);
		TArray<Chaos::FDeformableSimulationCollider*> Colliders;
		Colliders.Add(&Collider);
		FColliderTestCloth TestCloth(MoveTemp(Colliders));
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().AddDeformable(&TestCloth.Cloth);

		// External collisions are added by the first PreUpdate, which AddDeformable runs
		CHECK(Collider.GetNumGeometries() == 1);
		const TConstArrayView<FSolverVec3> Translations = Collider.GetCollisionTranslations(&Scene.GetSolver(), &TestCloth.Cloth, FSimulationColliderBase::ECollisionDataType::External);
		REQUIRE(Translations.Num() == 1);
		CHECK(Translations[0].Size() < 1.e-3f);
		const TConstArrayView<Chaos::FImplicitObjectPtr> Geometries = Collider.GetCollisionGeometry(&Scene.GetSolver(), &TestCloth.Cloth, FSimulationColliderBase::ECollisionDataType::External);
		REQUIRE(Geometries.Num() == 1);
		const Chaos::FSphere* const Sphere = Geometries[0] ? Geometries[0]->GetObject<Chaos::FSphere>() : nullptr;
		REQUIRE(Sphere != nullptr);
		CHECK((Sphere->GetCenterf() - FVector3f(0.f, 0.f, ColliderTestCenterZ)).Size() < 1.e-3f);
		CHECK(FMath::IsNearlyEqual(Sphere->GetRadiusf(), ColliderTestRadius, 1.e-3f));

		Scene.Simulate(ColliderTestNumFrames);
		const float MinDistance = GetColliderTestMinDistance(TestCloth.Cloth.GetParticlePositions());
		INFO("Closest particle to the sphere center = " << MinDistance << ", radius = " << ColliderTestRadius);
		CHECK(AreAllFinite(TestCloth.Cloth.GetParticlePositions()));
		CHECK(MinDistance > ColliderTestRadius);
	}

	SECTION("BaselineWithoutColliderFallsIntoSphere")
	{
		TArray<Chaos::FDeformableSimulationCollider*> NoColliders;
		FColliderTestCloth TestCloth(MoveTemp(NoColliders));
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().AddDeformable(&TestCloth.Cloth);
		Scene.Simulate(ColliderTestNumFrames);
		const float MinDistance = GetColliderTestMinDistance(TestCloth.Cloth.GetParticlePositions());
		INFO("Closest particle to the sphere center = " << MinDistance << ", radius = " << ColliderTestRadius);
		CHECK(MinDistance < ColliderTestRadius - 5.f);
	}

	SECTION("CollisionDataChangeIsPickedUp")
	{
		Chaos::FDeformableSimulationCollider Collider(/*InPhysicsAsset =*/ nullptr, /*InReferenceSkeleton =*/ nullptr);
		TArray<Chaos::FDeformableSimulationCollider*> Colliders;
		Colliders.Add(&Collider);
		FColliderTestCloth TestCloth(MoveTemp(Colliders));
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().AddDeformable(&TestCloth.Cloth);
		CHECK(Collider.GetNumGeometries() == 0);

		// External data set after the cloth was added is re-added on the next update
		Collider.SetCollisionData(&CollisionData);
		Scene.Simulate(ColliderTestNumFrames);
		CHECK(Collider.GetNumGeometries() == 1);
		const float MinDistance = GetColliderTestMinDistance(TestCloth.Cloth.GetParticlePositions());
		INFO("Closest particle to the sphere center = " << MinDistance << ", radius = " << ColliderTestRadius);
		CHECK(MinDistance > ColliderTestRadius);
	}
}
