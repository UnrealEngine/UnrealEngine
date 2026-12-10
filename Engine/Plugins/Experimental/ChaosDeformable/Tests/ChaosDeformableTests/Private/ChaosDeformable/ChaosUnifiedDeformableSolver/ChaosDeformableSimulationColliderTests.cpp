// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableRecordingDebugDraw.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/ImplicitObject.h"
#include "Chaos/PBDSoftBodyCollisionConstraint.h"
#include "Chaos/Sphere.h"
#include "ClothCollisionData.h"
#include "ClothCollisionPrim.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCollider.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "Math/Transform.h"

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
		explicit FColliderTestCloth(TArray<Chaos::FDeformableSimulationCollider*>&& Colliders,
			TArray<FFakeMeshLOD>&& LODs = MakeColliderTestLODs(),
			const TSharedPtr<FManagedArrayCollection>& Collection = MakeClothPropertyCollection())
			: Mesh(MoveTemp(LODs))
			, Config(TArray<TSharedPtr<const FManagedArrayCollection>>({ Collection }))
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

#if CHAOS_DEBUG_DRAW
namespace ChaosDeformableTests::Private
{
	// Cloth patch on the sphere top, small enough for the default friction to hold every particle in place
	constexpr int32 ColliderDrawTestNumCells = 4;
	constexpr float ColliderDrawTestSpacing = 2.f;
	constexpr float ColliderDrawTestDropHeight = 2.f;
	constexpr int32 ColliderDrawTestNumFrames = 30;
	constexpr double ColliderDrawTestGapTolerance = 0.05;
	constexpr double ColliderDrawTestShapeTolerance = 1.e-2;
	// FDefaultFabric::CollisionThickness (CollectionClothFabricFacade.h), also the collision constraint default
	constexpr float ColliderDrawTestCollisionThickness = Chaos::Softs::FPBDSoftBodyCollisionConstraint::DefaultCollisionThickness;

	TArray<FFakeMeshLOD> MakeColliderDrawTestLODs()
	{
		constexpr float HalfSize = 0.5f * ColliderDrawTestNumCells * ColliderDrawTestSpacing;
		TArray<FFakeMeshLOD> LODs;
		LODs.Add(MakeGridLOD(ColliderDrawTestNumCells + 1, ColliderDrawTestNumCells + 1, ColliderDrawTestSpacing,
			FVector3f(-HalfSize, -HalfSize, ColliderTestCenterZ + ColliderTestRadius + ColliderDrawTestDropHeight)));
		return LODs;
	}

	FVector GetColliderDrawTestWorldPosition(Chaos::Softs::FUnifiedDeformableSolver& Solver, const FSolverVec3& Position)
	{
		return FVector(Solver.GetLocalSpaceLocation()) + Solver.GetLocalSpaceScale() * FVector(Position);
	}

	/** Circles of the drawn wire spheres: chains of connected lines, fitted through three of their points. */
	TArray<FRecordingDebugDraw::FSphere> GetDrawnCircles(const FRecordingDebugDraw& Draw)
	{
		const TArray<FRecordingDebugDraw::FLine>& Lines = Draw.GetLines();
		TArray<FRecordingDebugDraw::FSphere> Circles;
		int32 ChainStart = 0;
		for (int32 Index = 1; Index <= Lines.Num(); ++Index)
		{
			if (Index < Lines.Num() && Lines[Index].Start == Lines[Index - 1].End)
			{
				continue;
			}
			const int32 NumSegments = Index - ChainStart;
			if (NumSegments >= 3)
			{
				const FVector A = Lines[ChainStart].Start;
				const FVector B = Lines[ChainStart + NumSegments / 3].Start;
				const FVector C = Lines[ChainStart + 2 * NumSegments / 3].Start;
				const FVector CA = A - C;
				const FVector CB = B - C;
				const FVector PlaneNormal = FVector::CrossProduct(CA, CB);
				const double PlaneNormalSizeSquared = PlaneNormal.SizeSquared();
				if (PlaneNormalSizeSquared > UE_DOUBLE_SMALL_NUMBER)
				{
					const FVector Center = C + FVector::CrossProduct(CA.SizeSquared() * CB - CB.SizeSquared() * CA, PlaneNormal) / (2. * PlaneNormalSizeSquared);
					Circles.Add({ Center, (A - Center).Size() });
				}
			}
			ChainStart = Index;
		}
		return Circles;
	}

	/** Both collision draw modes show one sphere at the collider position, and every particle rests on it inflated by the collision thickness. */
	void CheckClothRestsOnDrawnSphere(FDeformableSolverTestScene& Scene, TConstArrayView<FSolverVec3> Positions, const FVector& ColliderCenter)
	{
		for (const EDeformableDebugDraw Mode : { EDeformableDebugDraw::Collision, EDeformableDebugDraw::CollisionWireframe })
		{
			INFO("Debug draw mode " << (int32)Mode);
			const TArray<FRecordingDebugDraw::FSphere> Circles = GetDrawnCircles(RecordDebugDraw(Scene, Mode));
			REQUIRE_FALSE(Circles.IsEmpty());
			const FRecordingDebugDraw::FSphere& DrawnSphere = Circles[0];
			for (const FRecordingDebugDraw::FSphere& Circle : Circles)
			{
				CHECK((Circle.Center - DrawnSphere.Center).Size() < ColliderDrawTestShapeTolerance);
				CHECK_THAT(Circle.Radius, Catch::Matchers::WithinAbs(DrawnSphere.Radius, ColliderDrawTestShapeTolerance));
			}
			INFO("Drawn sphere center " << DrawnSphere.Center.X << ", " << DrawnSphere.Center.Y << ", " << DrawnSphere.Center.Z << ", radius " << DrawnSphere.Radius << "; collider center Z " << ColliderCenter.Z);
			CHECK((DrawnSphere.Center - ColliderCenter).Size() < ColliderDrawTestShapeTolerance);

			for (int32 Index = 0; Index < Positions.Num(); ++Index)
			{
				const double DistanceToDrawnSurface = (GetColliderDrawTestWorldPosition(Scene.GetSolver(), Positions[Index]) - DrawnSphere.Center).Size() - DrawnSphere.Radius;
				INFO("Particle " << Index << " distance to the drawn sphere surface = " << DistanceToDrawnSurface);
				CHECK_THAT(DistanceToDrawnSurface, Catch::Matchers::WithinAbs(ColliderDrawTestCollisionThickness, ColliderDrawTestGapTolerance));
			}
		}
	}
}

// Test: Collision and CollisionWireframe debug draws against what the collision constraint collides with (FDeformableSimulationBase::DebugDrawCollision)
// Setup: 5x5 cloth patch, collision only, settled for 30 frames on an external basic-shape sphere; then the sphere's component rises for 10 frames, or its collision particles get disabled
// Verify: Every particle rests on the drawn sphere inflated by the collision thickness, also right after the sphere moved; a disabled collider releases the cloth and is not drawn
TEST_CASE("DeformableSimulationColliderDebugDraw", "[ChaosDeformable][Collision][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::FSimulationColliderBase;

	FClothCollisionData CollisionData;
	CollisionData.Spheres.Emplace(ColliderTestRadius, FVector(0., 0., (double)ColliderTestCenterZ), INDEX_NONE);
	Chaos::FDeformableSimulationCollider Collider(/*InPhysicsAsset =*/ nullptr, /*InReferenceSkeleton =*/ nullptr);
	Collider.SetCollisionData(&CollisionData);
	TArray<Chaos::FDeformableSimulationCollider*> Colliders;
	Colliders.Add(&Collider);
	FColliderTestCloth TestCloth(MoveTemp(Colliders), MakeColliderDrawTestLODs());
	FDeformableSolverTestScene Scene;
	Scene.GetSolver().AddDeformable(&TestCloth.Cloth);
	Scene.Simulate(ColliderDrawTestNumFrames);
	const FVector ColliderCenter(0., 0., (double)ColliderTestCenterZ);

	SECTION("RestingClothLiesOnDrawnSphere")
	{
		CheckClothRestsOnDrawnSphere(Scene, TestCloth.Cloth.GetParticlePositions(), ColliderCenter);
	}

	SECTION("RestingClothLiesOnDrawnMovingSphere")
	{
		constexpr int32 NumMovingFrames = 10;
		constexpr double RisePerFrame = 0.5;
		const float StartZ = GetAveragePosition(TestCloth.Cloth.GetParticlePositions()).Z;
		for (int32 Frame = 1; Frame <= NumMovingFrames; ++Frame)
		{
			TestCloth.Mesh.SetComponentToWorldTransform(FTransform(FVector(0., 0., Frame * RisePerFrame)));
			Scene.Simulate();
		}
		const float Rise = GetAveragePosition(TestCloth.Cloth.GetParticlePositions()).Z - StartZ;
		INFO("Cloth rise = " << Rise);
		CHECK(Rise > 0.5 * NumMovingFrames * RisePerFrame);
		CheckClothRestsOnDrawnSphere(Scene, TestCloth.Cloth.GetParticlePositions(), ColliderCenter + FVector(0., 0., NumMovingFrames * RisePerFrame));
	}

	SECTION("DisabledColliderIsNotDrawn")
	{
		const int32 CollisionRangeId = Collider.GetCollisionRangeId(&Scene.GetSolver(), &TestCloth.Cloth, FSimulationColliderBase::ECollisionDataType::External);
		REQUIRE(CollisionRangeId != INDEX_NONE);
		// What the collider does to the collision particles of a deactivated collision LOD
		Scene.GetSolver().EnableCollisionParticles(CollisionRangeId, false);
		Scene.Simulate(ColliderTestNumFrames);
		const float MinDistance = GetColliderTestMinDistance(TestCloth.Cloth.GetParticlePositions());
		INFO("Closest particle to the sphere center = " << MinDistance << ", radius = " << ColliderTestRadius);
		CHECK(MinDistance < ColliderTestRadius - 5.f);
		CHECK(RecordDebugDraw(Scene, EDeformableDebugDraw::Collision).GetLines().IsEmpty());
		CHECK(RecordDebugDraw(Scene, EDeformableDebugDraw::CollisionWireframe).GetLines().IsEmpty());
	}
}

// Test: ClothCollisionThickness debug draw against the gap the collision constraint keeps
// Setup: 5x5 cloth patch, collision only, settled for 30 frames on an external basic-shape sphere; FDefaultFabric thicknesses (collision 1 cm, cloth 0),
// or a cloth thickness map painted from 0 to 1 across the patch with Low 0 and High 1 cm
// Verify: Every particle is drawn a sphere centered on it whose radius is the particle's resting distance to the collider surface; the painted map spreads the resting distances
TEST_CASE("DeformableSimulationColliderThicknessDebugDraw", "[ChaosDeformable][Collision][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const bool bPaintedClothThickness = GENERATE(false, true);
	INFO("Painted cloth thickness = " << bPaintedClothThickness);

	TArray<FFakeMeshLOD> LODs = MakeColliderDrawTestLODs();
	const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
	if (bPaintedClothThickness)
	{
		// SimulationCollisionConfigNode names the map after the property and makes it animatable; the key is private on FPBDSoftBodyCollisionConstraint
		const FName WeightMapName("ClothCollisionThickness");
		const float MinX = LODs[0].Positions[0].X;
		TArray<float> Weights;
		for (const FVector3f& Position : LODs[0].Positions)
		{
			Weights.Add((Position.X - MinX) / (ColliderDrawTestNumCells * ColliderDrawTestSpacing));
		}
		LODs[0].AddWeightMap(WeightMapName, MoveTemp(Weights));
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		const int32 KeyIndex = Properties.AddWeightedFloatValue(WeightMapName, FVector2f(0.f, ColliderDrawTestCollisionThickness), /*bEnabled =*/ true, /*bAnimatable =*/ true);
		Properties.SetStringValue(KeyIndex, WeightMapName.ToString());
	}

	FClothCollisionData CollisionData;
	CollisionData.Spheres.Emplace(ColliderTestRadius, FVector(0., 0., (double)ColliderTestCenterZ), INDEX_NONE);
	Chaos::FDeformableSimulationCollider Collider(/*InPhysicsAsset =*/ nullptr, /*InReferenceSkeleton =*/ nullptr);
	Collider.SetCollisionData(&CollisionData);
	TArray<Chaos::FDeformableSimulationCollider*> Colliders;
	Colliders.Add(&Collider);
	FColliderTestCloth TestCloth(MoveTemp(Colliders), MoveTemp(LODs), Collection);
	FDeformableSolverTestScene Scene;
	Scene.GetSolver().AddDeformable(&TestCloth.Cloth);
	Scene.Simulate(ColliderDrawTestNumFrames);

	const TArray<FRecordingDebugDraw::FSphere> Circles = GetDrawnCircles(RecordDebugDraw(Scene, EDeformableDebugDraw::ClothCollisionThickness));
	const TConstArrayView<FSolverVec3> Positions = TestCloth.Cloth.GetParticlePositions();
	const FVector ColliderCenter(0., 0., (double)ColliderTestCenterZ);
	double MinRestingDistance = TNumericLimits<double>::Max();
	double MaxRestingDistance = TNumericLimits<double>::Lowest();
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		const FVector Position = GetColliderDrawTestWorldPosition(Scene.GetSolver(), Positions[Index]);
		const double RestingDistance = (Position - ColliderCenter).Size() - ColliderTestRadius;
		MinRestingDistance = FMath::Min(MinRestingDistance, RestingDistance);
		MaxRestingDistance = FMath::Max(MaxRestingDistance, RestingDistance);
		INFO("Particle " << Index << " resting distance to the collider surface = " << RestingDistance);
		int32 NumCirclesOnParticle = 0;
		for (const FRecordingDebugDraw::FSphere& Circle : Circles)
		{
			if ((Circle.Center - Position).Size() < ColliderDrawTestShapeTolerance)
			{
				++NumCirclesOnParticle;
				CHECK_THAT(Circle.Radius, Catch::Matchers::WithinAbs(RestingDistance, ColliderDrawTestGapTolerance));
			}
		}
		CHECK(NumCirclesOnParticle > 0);
	}
	if (bPaintedClothThickness)
	{
		INFO("Resting distances from " << MinRestingDistance << " to " << MaxRestingDistance);
		CHECK(MaxRestingDistance - MinRestingDistance > 0.5 * ColliderDrawTestCollisionThickness);
	}
}
#endif // CHAOS_DEBUG_DRAW
