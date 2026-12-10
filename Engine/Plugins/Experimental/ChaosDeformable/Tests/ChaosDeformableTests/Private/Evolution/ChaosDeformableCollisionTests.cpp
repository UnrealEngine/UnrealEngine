// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHelpers.h"
#include "Chaos/PBDTriangleMeshCollisions.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetDynamicWeakConstraintCreator.h"


// Test: Offset geometric contact collision detection between cloth soft bodies
// Setup: Dynamic cube falling onto static cloth with FCrossAssetDynamicSpringConstraintCreator
// Verify: Point-triangle detection prevents penetration within repulsion radius; broad phase rejects distant bodies; conservative bounds work
TEST_CASE("DeformableOffsetGeometricContact", "[ChaosDeformable][Evolution][OffsetGeometricContact]")
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	TSharedPtr<FManagedArrayCollection> Collection = ChaosDeformableTests::CreateZeroDampingCollection();
	FCollectionPropertyMutableFacade PropertyCollection(Collection);

	const int32 GroupId = ChaosDeformableTests::DefaultGroupId;
	const int32 NumFrames = ChaosDeformableTests::DefaultNumFrames;
	const int32 NumIterations = ChaosDeformableTests::DefaultNumIterations;
	const int32 FPS = ChaosDeformableTests::DefaultFPS;

	// Helper: make all particles in a soft body kinematic.
	auto SetAllKinematic = [](FDeformableEvolution& Evolution, int32 SoftBodyId)
	{
		FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
		{
			ChaosDeformableTests::SetParticleKinematic(Particles, ParticleIdx);
		}
	};

	// Helper: create collision property collection with UseAssetCollisions enabled.
	// SearchRadius varies per test (BroadPhaseAABB uses a small radius to test rejection).
	auto CreateCollisionCollection = [](FSolverReal SearchRadius, FSolverReal Stiffness = (FSolverReal)10000., FSolverReal RepulsionRadius = (FSolverReal)3.)
		-> TSharedPtr<FManagedArrayCollection>
	{
		TSharedPtr<FManagedArrayCollection> Coll = MakeShared<FManagedArrayCollection>(FManagedArrayCollection());
		FCollectionPropertyMutableFacade Props(Coll);
		Props.DefineSchema();
		const int32 Idx = Props.AddProperty(FName(TEXT("UseAssetCollisions")));
		Props.SetValue(Idx, true);
		Props.AddWeightedFloatValue(FName(TEXT("AssetCollisionStiffness")), FVector2f(Stiffness, Stiffness));
		Props.AddWeightedFloatValue(FName(TEXT("AssetCollisionSearchRadius")), FVector2f(SearchRadius, SearchRadius));
		Props.AddWeightedFloatValue(FName(TEXT("AssetCollisionRepulsionRadius")), FVector2f(RepulsionRadius, RepulsionRadius));
		return Coll;
	};

	// Helper: initialize cross-asset collision infrastructure on pre-constructed objects.
	auto SetupCollisionDetection = [](
		FDeformableEvolution* Evolution,
		const TSharedPtr<FManagedArrayCollection>& DeformableCollection,
		const TArray<const FTriangleMesh*>& TriMeshes,
		const TArray<int32>& NumParticlesPerBody,
		TSharedRef<FDeformableCrossAssetConstraints>& OutCrossAssetConstraints,
		FCrossAssetDynamicSpringConstraintCreator& OutDynamicCreator)
	{
		FCollectionPropertyMutableFacade DeformableProps(DeformableCollection);
		const TArray<TMap<FGuid, TArray<int32>>> PerAssetGuidMaps = { TMap<FGuid, TArray<int32>>() };
		TMap<int32, TSharedPtr<FDeformableSoftBodyConstraints>> ConstraintsMap;
		const TArray<TArray<TSharedRef<const FManagedArrayCollection>>> PerAssetDeformableCollections = { { DeformableCollection.ToSharedRef() } };
		OutCrossAssetConstraints->Initialize(Evolution, PerAssetDeformableCollections,
			DeformableProps, PerAssetGuidMaps, ConstraintsMap);

		OutDynamicCreator.Initialize(Evolution, DeformableCollection.ToSharedRef(),
			TriMeshes, NumParticlesPerBody, OutCrossAssetConstraints);
	};

	// Test: Point-triangle collision detection prevents cube from penetrating cloth
	// Setup: Static 2x cloth at Z=50 (all kinematic), dynamic unit cube centered above it at Z=55, search radius 20, ClothSize(CS) = 100
	// Geometry: Cloth spans [0,CS]×[0,CS] at Z=50. Cube spans [49.5,50.5]×[49.5,50.5]×[55,56], centered on cloth.
	//           Initial gap = 5 (within search radius). Cube falls under gravity.
	// Verify: Without collision — cube free-falls through cloth plane.
	//         With collision — all cube particles above cloth Z (no penetration) and within repulsion radius.
	SECTION("PointTriangleDetection")
	{
		const FSolverReal ClothSize = (FSolverReal)100.;
		const FSolverReal CubeSize = ChaosDeformableTests::DefaultFleshMeshSize;
		const FSolverVec3 ClothPos(0, 0, 50);
		// Center the cube on the cloth: cloth center X/Y = ClothSize/2, cube offset = (ClothSize - CubeSize) / 2
		const FSolverReal CubeXY = (ClothSize - CubeSize) / (FSolverReal)2.;
		const FSolverVec3 CubePos(CubeXY, CubeXY, 55);
		const FSolverReal RepulsionRadius = (FSolverReal)3.;

		// --- Baseline: no collision, cube should free-fall through the cloth plane ---
		{
			TUniquePtr<FDeformableEvolution> FreeEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

			FTriangleMesh FreeClothTriMesh;
			const int32 FreeClothBody = ChaosDeformableTests::InitSquareClothSoftBody(FreeClothTriMesh, *FreeEvolution, GroupId, ClothSize, ClothPos);
			SetAllKinematic(*FreeEvolution, FreeClothBody);

			TArray<TVec4<int32>> FreeTetMesh;
			const int32 FreeCubeBody = ChaosDeformableTests::InitCubeSoftBody(FreeTetMesh, *FreeEvolution, GroupId, CubeSize, CubePos);
			ChaosDeformableTests::AddExternalForceConstraint(*FreeEvolution, PropertyCollection, FreeCubeBody);

			ChaosDeformableTests::AdvanceTime(*FreeEvolution, PropertyCollection, NumFrames, NumIterations, FPS);

			// Without collision, cube should have fallen well below the cloth
			const FSolverReal FreeCubeZ = FreeEvolution->GetSoftBodyParticlesRange(FreeCubeBody).GetX(0).Z;
			INFO("Baseline (no collision): cube Z = " << FreeCubeZ << ", cloth Z = " << ClothPos.Z);
			CHECK(FreeCubeZ < ClothPos.Z);
		}

		// --- With collision: cube should be stopped above the cloth ---
		{
			TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
			// Note: switching the order of adding cloth and cube affects collision detection order and thus XPBD simulation results!!!
			FTriangleMesh ClothTriMesh;
			const int32 ClothBody = ChaosDeformableTests::InitSquareClothSoftBody(ClothTriMesh, *Evolution, GroupId, ClothSize, ClothPos);
			SetAllKinematic(*Evolution, ClothBody);

			TArray<TVec4<int32>> TetMesh;
			FTriangleMesh CubeTriMesh;
			const int32 CubeBody = ChaosDeformableTests::InitCubeSoftBody(TetMesh, *Evolution, GroupId, CubeSize, CubePos);
			ChaosDeformableTests::InitCubeSurfaceTriangleMesh(CubeTriMesh);
			ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, CubeBody);

			TSharedPtr<FManagedArrayCollection> DeformableCollection = CreateCollisionCollection(/*SearchRadius =*/ (FSolverReal)20., /*Stiffness =*/ (FSolverReal)10000., RepulsionRadius);
			TSharedRef<FDeformableCrossAssetConstraints> CrossAssetConstraints = MakeShared<FDeformableCrossAssetConstraints>();
			FCrossAssetDynamicSpringConstraintCreator DynamicCreator;
			SetupCollisionDetection(Evolution.Get(), DeformableCollection,
				{&ClothTriMesh, &CubeTriMesh},
				{Evolution->GetSoftBodyParticleNum(ClothBody), Evolution->GetSoftBodyParticleNum(CubeBody)},
				CrossAssetConstraints, DynamicCreator);

			ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, NumIterations, FPS);

			const FSolverReal ClothZ = Evolution->GetSoftBodyParticlesRange(ClothBody).GetX(0).Z;
			const FSolverParticlesRange CubeParticles = Evolution->GetSoftBodyParticlesRange(CubeBody);
			for (int32 ParticleIdx = 0; ParticleIdx < CubeParticles.Size(); ++ParticleIdx)
			{
				const FSolverReal ParticleZ = CubeParticles.GetX(ParticleIdx).Z;
				INFO("Cube particle " << ParticleIdx << " Z = " << ParticleZ << ", Cloth Z = " << ClothZ);
				CHECK(ParticleZ >= ClothZ);                     // No penetration
				CHECK(ParticleZ <= ClothZ + RepulsionRadius);   // Settled within repulsion radius
			}
		}
	}

	// Test: Cloth and cube side by side just beyond search radius free-fall without collision interaction
	// Setup: Dynamic cloth and dynamic cube side by side in X, nearest edges separated by just over SearchRadius
	// Geometry: Cloth at X=0 (rightmost X=1). Cube at X=(1 + SearchRadius + 1), leftmost X = SearchRadius + 2.
	//           Edge gap = SearchRadius + 1 > SearchRadius.
	// Verify: Both free-fall matching analytic displacement (broad phase rejects, no collision constraints)
	SECTION("BeyondSearchRadius")
	{
		const FSolverReal SearchRadius = (FSolverReal)5.;
		const FSolverReal RepulsionRadius = (FSolverReal)3.;

		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

		// Dynamic cloth on the left
		FTriangleMesh ClothTriMesh;
		const FSolverVec3 ClothPos(0, 0, 100);
		const int32 ClothBody = ChaosDeformableTests::InitSquareClothSoftBody(ClothTriMesh, *Evolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, ClothPos);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, ClothBody);

		// Dynamic cube to the right — nearest edge gap = SearchRadius + 1
		TArray<TVec4<int32>> TetMesh;
		FTriangleMesh CubeTriMesh;
		const FSolverVec3 CubePos(ChaosDeformableTests::DefaultClothMeshSize + SearchRadius + (FSolverReal)1., 0, 100);
		const int32 CubeBody = ChaosDeformableTests::InitCubeSoftBody(TetMesh, *Evolution, GroupId, ChaosDeformableTests::DefaultFleshMeshSize, CubePos);
		ChaosDeformableTests::InitCubeSurfaceTriangleMesh(CubeTriMesh);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, CubeBody);

		TSharedPtr<FManagedArrayCollection> DeformableCollection = CreateCollisionCollection(SearchRadius, /*Stiffness =*/ (FSolverReal)10000., RepulsionRadius);
		TSharedRef<FDeformableCrossAssetConstraints> CrossAssetConstraints = MakeShared<FDeformableCrossAssetConstraints>();
		FCrossAssetDynamicSpringConstraintCreator DynamicCreator;
		SetupCollisionDetection(Evolution.Get(), DeformableCollection,
			{&ClothTriMesh, &CubeTriMesh},
			{Evolution->GetSoftBodyParticleNum(ClothBody), Evolution->GetSoftBodyParticleNum(CubeBody)},
			CrossAssetConstraints, DynamicCreator);

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, NumIterations, FPS);

		// Both should free-fall independently — outside search radius, no collision detection
		const FSolverVec3 FreeFallDisp = ChaosDeformableTests::AnalyticForwardEulerDisplacement();
		const FSolverReal FreeFallTol = FreeFallDisp.Size() * UE_KINDA_SMALL_NUMBER;
		const FSolverVec3 ClothDisp = Evolution->GetSoftBodyParticlesRange(ClothBody).GetX(0) - ClothPos;
		const FSolverVec3 CubeDisp = Evolution->GetSoftBodyParticlesRange(CubeBody).GetX(0) - CubePos;
		INFO("Cloth disp = " << ClothDisp.Size() << ", Cube disp = " << CubeDisp.Size() << ", expected = " << FreeFallDisp.Size());
		CHECK((ClothDisp - FreeFallDisp).Size() < FreeFallTol);
		CHECK((CubeDisp - FreeFallDisp).Size() < FreeFallTol);
	}

	// Test: Conservative bounds slow both cloth and cube when within search radius
	// Setup: Dynamic cloth and dynamic cube side by side in X, nearest edges between RepulsionRadius and SearchRadius.
	//        Both fall under gravity. Conservative bounds from collision detection should slow their fall.
	// Geometry: Cloth at X=0 (rightmost X=1). Cube at X=(1 + midGap) where midGap = (SearchRadius+RepulsionRadius)/2.
	//           Edge gap = midGap. Both at same Z=100.
	// Verify: Both still fall downward (Z < initial); vertical displacement < free fall; no horizontal displacement.
	SECTION("ConservativeBounds")
	{
		const FSolverReal SearchRadius = (FSolverReal)20.;
		const FSolverReal RepulsionRadius = (FSolverReal)3.;

		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

		// Dynamic cloth on the left
		FTriangleMesh ClothTriMesh;
		const FSolverVec3 ClothPos(0, 0, 100);
		const int32 ClothBody = ChaosDeformableTests::InitSquareClothSoftBody(ClothTriMesh, *Evolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, ClothPos);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, ClothBody);

		// Dynamic cube to the right — nearest edge gap between repulsion and search radius
		TArray<TVec4<int32>> TetMesh;
		FTriangleMesh CubeTriMesh;
		const FSolverReal EdgeGap = (SearchRadius + RepulsionRadius) / (FSolverReal)2.;
		const FSolverVec3 CubePos(ChaosDeformableTests::DefaultClothMeshSize + EdgeGap, 0, 100);
		const int32 CubeBody = ChaosDeformableTests::InitCubeSoftBody(TetMesh, *Evolution, GroupId, ChaosDeformableTests::DefaultFleshMeshSize, CubePos);
		ChaosDeformableTests::InitCubeSurfaceTriangleMesh(CubeTriMesh);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, CubeBody);

		TSharedPtr<FManagedArrayCollection> DeformableCollection = CreateCollisionCollection(SearchRadius, /*Stiffness =*/ (FSolverReal)10000., RepulsionRadius);
		TSharedRef<FDeformableCrossAssetConstraints> CrossAssetConstraints = MakeShared<FDeformableCrossAssetConstraints>();
		FCrossAssetDynamicSpringConstraintCreator DynamicCreator;
		SetupCollisionDetection(Evolution.Get(), DeformableCollection,
			{&ClothTriMesh, &CubeTriMesh},
			{Evolution->GetSoftBodyParticleNum(ClothBody), Evolution->GetSoftBodyParticleNum(CubeBody)},
			CrossAssetConstraints, DynamicCreator);

		const TArray<FSolverVec3> ClothInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evolution, ClothBody);
		const TArray<FSolverVec3> CubeInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evolution, CubeBody);

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, NumIterations, FPS);

		const FSolverVec3 FreeFallDisp = ChaosDeformableTests::AnalyticForwardEulerDisplacement();
		const FSolverReal FreeFallMag = FreeFallDisp.Size();
		const FSolverVec3 FreeFallDir = FreeFallDisp.GetSafeNormal();

		auto CheckConservativeDisplacement = [&](const FSolverVec3& Disp, int32 ParticleIdx, const TCHAR* BodyName)
		{
			const FSolverReal Mag = Disp.Size();
			const FSolverVec3 Dir = Disp.GetSafeNormal();
			const FSolverReal DirDot = FSolverVec3::DotProduct(Dir, FreeFallDir);
			INFO(BodyName << " particle " << ParticleIdx << " disp = (" << Disp.X << ", " << Disp.Y << ", " << Disp.Z << "), mag = " << Mag);
			CHECK(Mag > (FSolverReal)0.);                                           // Did move
			CHECK(Mag < FreeFallMag);                                               // Slower than free fall
			CHECK_THAT(DirDot, Catch::Matchers::WithinAbs((FSolverReal)1., (FSolverReal)UE_KINDA_SMALL_NUMBER)); // Same direction as gravity
		};

		// Check cloth particles
		const FSolverParticlesRange ClothParticles = Evolution->GetSoftBodyParticlesRange(ClothBody);
		for (int32 ParticleIdx = 0; ParticleIdx < ClothParticles.Size(); ++ParticleIdx)
		{
			const FSolverVec3 Disp = ClothParticles.GetX(ParticleIdx) - ClothInitial[ParticleIdx];
			CheckConservativeDisplacement(Disp, ParticleIdx, TEXT("Cloth"));
		}

		// Check cube particles
		const FSolverParticlesRange CubeParticles = Evolution->GetSoftBodyParticlesRange(CubeBody);
		for (int32 ParticleIdx = 0; ParticleIdx < CubeParticles.Size(); ++ParticleIdx)
		{
			const FSolverVec3 Disp = CubeParticles.GetX(ParticleIdx) - CubeInitial[ParticleIdx];
			CheckConservativeDisplacement(Disp, ParticleIdx, TEXT("Cube"));
		}
	}
}

// Test: Collision range lifecycle (add, remove, recycle) and floor collision behavior
// Setup: Single particles with collision floor planes, testing add/remove/recycle and settling
// Verify: Floor stops particles; removal allows fall-through; recycled slots work; particle settles at floor
TEST_CASE("DeformableCollisionLifecycle", "[ChaosDeformable][Evolution][Collision]")
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	TSharedPtr<FManagedArrayCollection> Collection = ChaosDeformableTests::CreateZeroDampingCollection();
	FCollectionPropertyMutableFacade PropertyCollection(Collection);

	const FSolverVec3 HeightOffset = ChaosDeformableTests::DefaultHeightOffset;
	const int32 NumFrames = ChaosDeformableTests::DefaultNumFrames;
	const int32 NumIterations = ChaosDeformableTests::DefaultNumIterations;
	const int32 FPS = ChaosDeformableTests::DefaultFPS;

	// Test: Floor collision stops particle; removing floor allows exact freefall; slot recycling works
	// Setup: Particle at half the freefall distance above Z=0 floor — guaranteed to reach the floor.
	//        Phase 1: Floor at Z=0 — verify particle stays above floor.
	//        Phase 2: Remove floor, reset particle — verify exact freefall matching analytic.
	//        Phase 3: Add new collision range — verify slot recycling.
	SECTION("CollisionRangeLifecycle")
	{
		const int32 GroupId = ChaosDeformableTests::DefaultGroupId;
		const FSolverVec3 FreeFallDisp = ChaosDeformableTests::AnalyticForwardEulerDisplacement();
		const FSolverReal FreeFallTol = FreeFallDisp.Size() * UE_KINDA_SMALL_NUMBER;
		const FSolverVec3 StartPos = -FreeFallDisp / (FSolverReal)2.;

		// --- Phase 1: Floor stops the particle ---
		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		const int32 SoftBodyId = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, StartPos);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, SoftBodyId);

		TArrayCollectionArray<FSolverRigidTransform3> LastSubframeCollisionTransformsCCD;
		ChaosDeformableTests::RegisterCollisionTransformsArray(*Evolution, LastSubframeCollisionTransformsCCD);
		const int32 CollisionRange0 = ChaosDeformableTests::AddCollisionFloor(*Evolution, PropertyCollection, GroupId, SoftBodyId, LastSubframeCollisionTransformsCCD);
		CHECK(Evolution->IsCollisionParticleRangeActive(CollisionRange0));

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, NumIterations, FPS);

		// Particle rests at FloorZ + CollisionThickness
		const FSolverReal FloorZ = (FSolverReal)0.;
		const FSolverReal ExpectedRestZ = FloorZ + ChaosDeformableTests::DefaultCollisionThickness;
		const FSolverReal ZWithFloor = Evolution->GetSoftBodyParticlesRange(SoftBodyId).GetX(0).Z;
		INFO("With floor: particle Z = " << ZWithFloor << ", expected rest Z = " << ExpectedRestZ);
		CHECK_THAT(ZWithFloor, Catch::Matchers::WithinAbs(ExpectedRestZ, FreeFallTol));

		// --- Phase 2: Remove floor, reset particle, verify exact freefall ---
		Evolution->RemoveCollisionParticleRange(CollisionRange0);
		CHECK(!Evolution->IsCollisionParticleRangeActive(CollisionRange0));

		// Reset particle to initial state
		ChaosDeformableTests::ResetSoftBody(*Evolution, SoftBodyId, {StartPos});
		ChaosDeformableTests::ResetStartPose(Evolution->GetSoftBodyParticlesRange(SoftBodyId));

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, NumIterations, FPS);

		const FSolverVec3 DispNoFloor = Evolution->GetSoftBodyParticlesRange(SoftBodyId).GetX(0) - StartPos;
		INFO("Without floor: disp = (" << DispNoFloor.X << ", " << DispNoFloor.Y << ", " << DispNoFloor.Z << ")");
		CHECK((DispNoFloor - FreeFallDisp).Size() < FreeFallTol);

		// --- Phase 3: Add raised floor at 25% freefall height, reset particle, verify it stops there ---
		const FSolverVec3 Floor2Pos = -FreeFallDisp / (FSolverReal)4.;  // 25% of freefall height above origin
		const int32 CollisionRange1 = ChaosDeformableTests::AddCollisionFloor(
			*Evolution, PropertyCollection, GroupId, SoftBodyId, LastSubframeCollisionTransformsCCD, Floor2Pos);
		CHECK(CollisionRange1 == CollisionRange0);  // Recycled slot

		ChaosDeformableTests::ResetSoftBody(*Evolution, SoftBodyId, {StartPos});
		ChaosDeformableTests::ResetStartPose(Evolution->GetSoftBodyParticlesRange(SoftBodyId));

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, NumIterations, FPS);

		const FSolverReal ExpectedRestZ2 = Floor2Pos.Z + ChaosDeformableTests::DefaultCollisionThickness;
		const FSolverReal ZWithFloor2 = Evolution->GetSoftBodyParticlesRange(SoftBodyId).GetX(0).Z;
		INFO("With raised floor: particle Z = " << ZWithFloor2 << ", expected rest Z = " << ExpectedRestZ2);
		CHECK_THAT(ZWithFloor2, Catch::Matchers::WithinAbs(ExpectedRestZ2, FreeFallTol));
	}
}

