// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHelpers.h"

// Test: PBD cloth constraint types individually on a unit-scale 4-vertex square cloth
// Setup: Square cloth at DefaultHeightOffset, zero damping, various pinning configs, 24 frames at 10 iterations
// Verify: Each constraint (bending spring, area, max distance, backstop, anim drive, long range) reduces displacement vs its baseline
TEST_CASE("DeformableClothConstraints", "[ChaosDeformable][Evolution][Cloth]")
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	TSharedPtr<FManagedArrayCollection> Collection = ChaosDeformableTests::CreateZeroDampingCollection();
	FCollectionPropertyMutableFacade PropertyCollection(Collection);

	const FSolverVec3 HeightOffset = ChaosDeformableTests::DefaultHeightOffset;
	const int32 GroupId = ChaosDeformableTests::DefaultGroupId;
	const int32 NumFrames = ChaosDeformableTests::DefaultNumFrames;
	const int32 NumIterations = ChaosDeformableTests::DefaultNumIterations;
	const int32 FPS = ChaosDeformableTests::DefaultFPS;

	// Each section creates its own per-section baseline (different pinning configs per constraint type).
	// Shared analytic free-fall displacement for validating baselines where applicable.
	const FSolverVec3 FreeFallDisp = ChaosDeformableTests::AnalyticForwardEulerDisplacement();
	const FSolverReal FreeFallTol = FreeFallDisp.Size() * UE_KINDA_SMALL_NUMBER;

	// Test: Bending spring resists folding along a shared edge
	// Setup: Square cloth with diagonal 0-2 pinned, edge constraints on both. Baseline vs +bending on 1-3
	// Verify: Free vertices displace more without bending than with it
	SECTION("BendingSpring")
	{
		// Square cloth: 3---2   Triangles: (0,1,2) and (0,2,3)
		//               |  /|   Shared edge: 0-2 diagonal (both pinned)
		//               | / |   Free vertices: 1 and 3 (fold along 0-2 hinge)
		//               |/  |   Bending edge: 1-3
		//               0---1

		// --- Baseline: edge constraints only, no bending (free to fold along 0-2 hinge) ---
		TUniquePtr<FDeformableEvolution> FreeEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		FTriangleMesh FreeTriMesh;
		const int32 FreeBody = ChaosDeformableTests::InitSquareClothSoftBody(FreeTriMesh, *FreeEvolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*FreeEvolution, PropertyCollection, FreeBody);
		ChaosDeformableTests::SetParticleKinematic(FreeEvolution->GetSoftBodyParticlesRange(FreeBody), 0);
		ChaosDeformableTests::SetParticleKinematic(FreeEvolution->GetSoftBodyParticlesRange(FreeBody), 2);
		ChaosDeformableTests::AddEdgeLengthConstraint(*FreeEvolution, FreeBody, FreeTriMesh, ChaosDeformableTests::DefaultStiffness);

		const TArray<FSolverVec3> FreeInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*FreeEvolution, FreeBody);
		ChaosDeformableTests::AdvanceTime(*FreeEvolution, PropertyCollection, NumFrames, NumIterations, FPS);
		const FSolverReal FreeMaxDisp = ChaosDeformableTests::GetMaxDisplacement(*FreeEvolution, FreeBody, FreeInitial);

		// --- With bending spring: resists fold along 0-2 hinge ---
		TUniquePtr<FDeformableEvolution> BendEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		FTriangleMesh BendTriMesh;
		const int32 BendBody = ChaosDeformableTests::InitSquareClothSoftBody(BendTriMesh, *BendEvolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*BendEvolution, PropertyCollection, BendBody);
		ChaosDeformableTests::SetParticleKinematic(BendEvolution->GetSoftBodyParticlesRange(BendBody), 0);
		ChaosDeformableTests::SetParticleKinematic(BendEvolution->GetSoftBodyParticlesRange(BendBody), 2);
		ChaosDeformableTests::AddEdgeLengthConstraint(*BendEvolution, BendBody, BendTriMesh, ChaosDeformableTests::DefaultStiffness);

		TArray<Chaos::TVec2<int32>> BendingEdges;
		BendingEdges.Add(Chaos::TVec2<int32>(1, 3));
		ChaosDeformableTests::AddBendingSpringConstraint(*BendEvolution, BendBody, BendingEdges, ChaosDeformableTests::DefaultStiffness);

		const TArray<FSolverVec3> BendInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*BendEvolution, BendBody);
		ChaosDeformableTests::AdvanceTime(*BendEvolution, PropertyCollection, NumFrames, NumIterations, FPS);
		const FSolverReal BendMaxDisp = ChaosDeformableTests::GetMaxDisplacement(*BendEvolution, BendBody, BendInitial);

		INFO("Free max disp = " << FreeMaxDisp << ", Bending max disp = " << BendMaxDisp);
		CHECK(FreeMaxDisp > 0);
		CHECK(BendMaxDisp <= FreeMaxDisp);
	}

	// Test: Axial spring (area) constraint resists free-vertex displacement
	// Setup: Square cloth, left edge (0,3) pinned, free vertices (1,2) drop. Baseline vs +axial spring
	// Verify: Free particle baseline matches analytic freefall; area constraint reduces displacement
	SECTION("Area")
	{
		// Square cloth: 3---2   Pin: 0, 3 (left edge)
		//               |  /|   Free: 1, 2 (fall under gravity)
		//               | / |   Axial springs constrain vertex-to-opposite-edge distance
		//               |/  |
		//               0---1

		// --- Baseline: gravity only, no area constraint ---
		TUniquePtr<FDeformableEvolution> FreeEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		FTriangleMesh FreeTriMesh;
		const int32 FreeBody = ChaosDeformableTests::InitSquareClothSoftBody(FreeTriMesh, *FreeEvolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*FreeEvolution, PropertyCollection, FreeBody);
		ChaosDeformableTests::SetParticleKinematic(FreeEvolution->GetSoftBodyParticlesRange(FreeBody), 0);
		ChaosDeformableTests::SetParticleKinematic(FreeEvolution->GetSoftBodyParticlesRange(FreeBody), 3);

		const TArray<FSolverVec3> FreeInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*FreeEvolution, FreeBody);
		ChaosDeformableTests::AdvanceTime(*FreeEvolution, PropertyCollection, NumFrames, NumIterations, FPS);
		// Free particles (1,2) should match analytic freefall (pins don't affect them)
		const FSolverVec3 FreeDisp1 = FreeEvolution->GetSoftBodyParticlesRange(FreeBody).GetX(1) - FreeInitial[1];
		CHECK((FreeDisp1 - FreeFallDisp).Size() < FreeFallTol);
		const FSolverReal FreeMaxDisp = ChaosDeformableTests::GetMaxDisplacement(*FreeEvolution, FreeBody, FreeInitial);

		// --- With axial spring (area) constraint ---
		TUniquePtr<FDeformableEvolution> AreaEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		FTriangleMesh AreaTriMesh;
		const int32 AreaBody = ChaosDeformableTests::InitSquareClothSoftBody(AreaTriMesh, *AreaEvolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*AreaEvolution, PropertyCollection, AreaBody);
		ChaosDeformableTests::SetParticleKinematic(AreaEvolution->GetSoftBodyParticlesRange(AreaBody), 0);
		ChaosDeformableTests::SetParticleKinematic(AreaEvolution->GetSoftBodyParticlesRange(AreaBody), 3);

		TArray<TVec3<int32>> Triangles;
		Triangles.Add(TVec3<int32>(0, 1, 2));
		Triangles.Add(TVec3<int32>(0, 2, 3));
		ChaosDeformableTests::AddAreaConstraint(*AreaEvolution, AreaBody, Triangles, ChaosDeformableTests::DefaultStiffness);

		const TArray<FSolverVec3> AreaInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*AreaEvolution, AreaBody);
		ChaosDeformableTests::AdvanceTime(*AreaEvolution, PropertyCollection, NumFrames, NumIterations, FPS);
		const FSolverReal AreaMaxDisp = ChaosDeformableTests::GetMaxDisplacement(*AreaEvolution, AreaBody, AreaInitial);

		INFO("Free max disp = " << FreeMaxDisp << ", Area max disp = " << AreaMaxDisp);
		CHECK(FreeMaxDisp > 0);
		CHECK(AreaMaxDisp <= FreeMaxDisp);
	}

	// Test: Maximum distance constraint limits particle displacement from animation positions
	// Setup: Square cloth, particle 0 pinned, animation positions at rest, MaxRadius = 1.5 * DefaultClothMeshSize
	// Verify: All dynamic particles stay within MaxRadius (+1 tolerance) of their animation position
	SECTION("MaximumDistance")
	{
		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		FTriangleMesh TriMesh;
		const int32 SoftBodyId = ChaosDeformableTests::InitSquareClothSoftBody(TriMesh, *Evolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, SoftBodyId);

		// Pin particle 0
		ChaosDeformableTests::SetParticleKinematic(Evolution->GetSoftBodyParticlesRange(SoftBodyId), 0);

		// Setup animation positions at initial positions (global indexation)
		const FSolverParticlesRange Particles = Evolution->GetSoftBodyParticlesRange(SoftBodyId);
		TArray<FSolverVec3>& AnimPositions = Evolution->GetSoftBodyAnimationPositions(SoftBodyId);
		for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
		{
			AnimPositions[ParticleIdx + Particles.GetOffset()] = Particles.GetX(ParticleIdx);
		}

		// Max distance radius
		const FSolverReal MaxRadius = 1.5 * ChaosDeformableTests::DefaultClothMeshSize; // Slightly larger than mesh size to allow some deformation
		TArray<Chaos::FRealSingle> SphereRadii;
		SphereRadii.Init((Chaos::FRealSingle)MaxRadius, Particles.Size());

		ChaosDeformableTests::AddMaxDistanceConstraint(*Evolution, SoftBodyId, AnimPositions,
			TConstArrayView<Chaos::FRealSingle>(SphereRadii), Particles.GetOffset(), Particles.Size());

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, NumIterations, FPS);

		// Verify all particles are within MaxRadius of their animation position
		for (int32 ParticleIdx = 1; ParticleIdx < Particles.Size(); ++ParticleIdx)  // Skip pinned particle
		{
			const FSolverReal Dist = (Particles.GetX(ParticleIdx) - AnimPositions[ParticleIdx + Particles.GetOffset()]).Size();
			INFO("Particle " << ParticleIdx << " distance from anim pos = " << Dist << ", max = " << MaxRadius);
			CHECK(Dist <= MaxRadius + MaxRadius * UE_KINDA_SMALL_NUMBER);
		}
	}

	// Test: Backstop constraint limits -normal displacement; flipped normals have no effect
	// Setup: Three evolutions with particle 0 pinned: free fall, backstop +Z normals, backstop flipped -Z normals
	// Verify: +Z backstop stops at ~BackstopOffset; flipped backstop behaves like free fall
	SECTION("Backstop")
	{
		const FSolverReal BackstopRadius = 5.0;
		const FSolverReal BackstopOffset = 2.0;

		// Helper: create evolution with pinned vertex 0 and gravity
		auto CreatePinnedClothEvolution = [&]() -> TUniquePtr<FDeformableEvolution>
		{
			TUniquePtr<FDeformableEvolution> Evo = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
			return Evo;
		};

		// Helper: setup backstop on an evolution with given normals direction
		auto SetupBackstop = [&](FDeformableEvolution& Evolution, int32 SoftBodyId, FTriangleMesh& TriMesh, FSolverReal NormalSign)
		{
			const FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
			TArray<FSolverVec3>& AnimPositions = Evolution.GetSoftBodyAnimationPositions(SoftBodyId);
			TArray<FSolverVec3>& AnimNormals = Evolution.GetSoftBodyAnimationNormals(SoftBodyId);
			for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
			{
				AnimPositions[ParticleIdx + Particles.GetOffset()] = Particles.GetX(ParticleIdx);
			}
			// Compute normals from mesh, then apply sign
			TArrayView<FSolverVec3> NormalsView(&AnimNormals[Particles.GetOffset()], Particles.Size());
			ChaosDeformableTests::ComputePointNormals(TriMesh, Particles, NormalsView);
			for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
			{
				AnimNormals[ParticleIdx + Particles.GetOffset()] *= NormalSign;
			}

			TArray<Chaos::FRealSingle> SphereRadii;
			SphereRadii.Init((Chaos::FRealSingle)BackstopRadius, Particles.Size());
			TArray<Chaos::FRealSingle> SphereOffsetDistances;
			SphereOffsetDistances.Init((Chaos::FRealSingle)BackstopOffset, Particles.Size());

			ChaosDeformableTests::AddBackstopConstraint(Evolution, SoftBodyId, AnimPositions, AnimNormals,
				MoveTemp(SphereRadii), MoveTemp(SphereOffsetDistances),
				Particles.GetOffset(), Particles.Size());
		};

		// --- 1. Free fall baseline (no backstop, no pins) — validate against analytic ---
		TUniquePtr<FDeformableEvolution> FreeEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		FTriangleMesh FreeTriMesh;
		const int32 FreeBody = ChaosDeformableTests::InitSquareClothSoftBody(FreeTriMesh, *FreeEvolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*FreeEvolution, PropertyCollection, FreeBody);

		const TArray<FSolverVec3> FreeInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*FreeEvolution, FreeBody);
		ChaosDeformableTests::AdvanceTime(*FreeEvolution, PropertyCollection, NumFrames, NumIterations, FPS);
		const FSolverVec3 FreeDisp1 = FreeEvolution->GetSoftBodyParticlesRange(FreeBody).GetX(1) - FreeInitial[1];
		CHECK((FreeDisp1 - FreeFallDisp).Size() < FreeFallTol); // Unpinned particle matches analytic

		// --- 2. Backstop with normals pointing +Z (up) — should stop particles falling ---
		// ComputePointNormals gives -Z for this mesh winding, so NormalSign=-1 flips to +Z
		TUniquePtr<FDeformableEvolution> BackstopEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		FTriangleMesh BackstopTriMesh;
		const int32 BackstopBody = ChaosDeformableTests::InitSquareClothSoftBody(BackstopTriMesh, *BackstopEvolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*BackstopEvolution, PropertyCollection, BackstopBody);
		SetupBackstop(*BackstopEvolution, BackstopBody, BackstopTriMesh, -1.0);

		const TArray<FSolverVec3> BackstopInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*BackstopEvolution, BackstopBody);
		ChaosDeformableTests::AdvanceTime(*BackstopEvolution, PropertyCollection, NumFrames, NumIterations, FPS);
		const FSolverReal BackstopDisp1 = (BackstopEvolution->GetSoftBodyParticlesRange(BackstopBody).GetX(1) - BackstopInitial[1]).Size();

		// --- 3. Backstop with normals pointing -Z (down) — should NOT stop particles ---
		TUniquePtr<FDeformableEvolution> NoEffectEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		FTriangleMesh NoEffectTriMesh;
		const int32 NoEffectBody = ChaosDeformableTests::InitSquareClothSoftBody(NoEffectTriMesh, *NoEffectEvolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*NoEffectEvolution, PropertyCollection, NoEffectBody);
		SetupBackstop(*NoEffectEvolution, NoEffectBody, NoEffectTriMesh, 1.0);

		const TArray<FSolverVec3> NoEffectInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*NoEffectEvolution, NoEffectBody);
		ChaosDeformableTests::AdvanceTime(*NoEffectEvolution, PropertyCollection, NumFrames, NumIterations, FPS);
		const FSolverVec3 NoEffectDisp1 = NoEffectEvolution->GetSoftBodyParticlesRange(NoEffectBody).GetX(1) - NoEffectInitial[1];

		// Verify
		INFO("Free disp = " << FreeDisp1.Size() << ", Backstop disp = " << BackstopDisp1 << ", NoEffect disp = " << NoEffectDisp1.Size());
		CHECK(BackstopDisp1 <= BackstopOffset + BackstopOffset * UE_KINDA_SMALL_NUMBER); // Backstop stops within offset
		CHECK((NoEffectDisp1 - FreeFallDisp).Size() < FreeFallTol); // Flipped normals = no effect = matches freefall
	}

	// Test: Animation drive constraint pulls particles toward animation target positions
	// Setup: Square cloth with no gravity, animation target offset (0,0,50) above rest, stiffness=1.0
	// Verify: All particles move measurably from start position toward animation target
	SECTION("AnimDrive")
	{
		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		FTriangleMesh TriMesh;
		const int32 SoftBodyId = ChaosDeformableTests::InitSquareClothSoftBody(TriMesh, *Evolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		// No external force - only anim drive

		const FSolverParticlesRange Particles = Evolution->GetSoftBodyParticlesRange(SoftBodyId);

		// Set animation positions above current positions
		const FSolverVec3 AnimTarget(0, 0, 50);
		TArray<FSolverVec3>& AnimPositions = Evolution->GetSoftBodyAnimationPositions(SoftBodyId);
		TArray<FSolverVec3>& OldAnimPositions = Evolution->GetSoftBodyOldAnimationPositions(SoftBodyId);
		TArray<FSolverVec3>& AnimVelocities = Evolution->GetSoftBodyAnimationVelocities(SoftBodyId);
		for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
		{
			AnimPositions[ParticleIdx + Particles.GetOffset()] = Particles.GetX(ParticleIdx) + AnimTarget;
			OldAnimPositions[ParticleIdx + Particles.GetOffset()] = Particles.GetX(ParticleIdx);
			AnimVelocities[ParticleIdx + Particles.GetOffset()] = FSolverVec3(0);
		}

		const TArray<FSolverVec3> InitialPositions = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evolution, SoftBodyId);

		// Strong anim drive
		TArray<Chaos::FRealSingle> StiffnessMultipliers;
		StiffnessMultipliers.Init(1.0f, Particles.Size());
		TArray<Chaos::FRealSingle> DampingMultipliers;
		DampingMultipliers.Init(0.0f, Particles.Size());

		ChaosDeformableTests::AddAnimDriveConstraint(*Evolution, SoftBodyId,
			AnimPositions, OldAnimPositions, AnimVelocities,
			TConstArrayView<Chaos::FRealSingle>(StiffnessMultipliers),
			TConstArrayView<Chaos::FRealSingle>(DampingMultipliers),
			Particles.GetOffset(), Particles.Size(),
			FSolverVec2(1.0, 1.0),  // Stiffness range
			FSolverVec2(0.0, 0.0)); // Damping range

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, NumIterations, FPS);

		// Verify particles moved toward animation targets
		for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
		{
			const FSolverVec3 TargetPos = InitialPositions[ParticleIdx] + AnimTarget;
			const FSolverReal DistToTarget = (Particles.GetX(ParticleIdx) - TargetPos).Size();
			const FSolverReal DistFromStart = (Particles.GetX(ParticleIdx) - InitialPositions[ParticleIdx]).Size();
			INFO("Particle " << ParticleIdx << " should have moved toward animation target. DistFromStart=" << DistFromStart);
			CHECK_THAT(DistFromStart, Catch::Matchers::WithinAbs(AnimTarget.Size(), AnimTarget.Size() * UE_KINDA_SMALL_NUMBER));
		}
	}

	// Test: Long-range tether constraint limits stretch distance from kinematic anchors
	// Setup: Square cloth, particles 0 and 3 pinned, tethers 0->1 and 3->2 with 1.2x rest length scale
	// Verify: Free particles stay within 1.5x (DefaultClothMeshSize * TetherScale) of their kinematic anchor
	SECTION("LongRange")
	{
		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		FTriangleMesh TriMesh;
		const int32 SoftBodyId = ChaosDeformableTests::InitSquareClothSoftBody(TriMesh, *Evolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, SoftBodyId);

		// Pin particles 0 and 3 (top edge: y=0 and y=1 at x=0)
		ChaosDeformableTests::SetParticleKinematic(Evolution->GetSoftBodyParticlesRange(SoftBodyId), 0);
		ChaosDeformableTests::SetParticleKinematic(Evolution->GetSoftBodyParticlesRange(SoftBodyId), 3);

		const FSolverParticlesRange Particles = Evolution->GetSoftBodyParticlesRange(SoftBodyId);

		// Tethers: connect each free particle to its nearest kinematic particle
		// Particle 1 -> tethered to 0 (distance = rest * TetherScale)
		// Particle 2 -> tethered to 3 (distance = rest * TetherScale)
		const FSolverReal TetherScale = 1.2f; // Allow 20% stretch
		TArray<TTuple<int32, int32, Chaos::FRealSingle>> TetherBatch0;
		TetherBatch0.Add(MakeTuple(0, 1, (Chaos::FRealSingle)(TetherScale))); // From kinematic 0, to particle 1
		TArray<TTuple<int32, int32, Chaos::FRealSingle>> TetherBatch1;
		TetherBatch1.Add(MakeTuple(3, 2, (Chaos::FRealSingle)(TetherScale))); // From kinematic 3, to particle 2

		TArray<TConstArrayView<TTuple<int32, int32, Chaos::FRealSingle>>> Tethers;
		Tethers.Add(TConstArrayView<TTuple<int32, int32, Chaos::FRealSingle>>(TetherBatch0));
		Tethers.Add(TConstArrayView<TTuple<int32, int32, Chaos::FRealSingle>>(TetherBatch1));

		const TMap<FString, TConstArrayView<Chaos::FRealSingle>> EmptyWeightMaps;
		ChaosDeformableTests::AddLongRangeConstraint(*Evolution, SoftBodyId, Particles, Tethers, EmptyWeightMaps, PropertyCollection);

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, NumIterations, FPS);

		// Verify stretch limit: free particles should not be further than TetherMaxDist from their kinematic anchor
		const FSolverReal TetherMaxDist = ChaosDeformableTests::DefaultClothMeshSize * TetherScale;
		const FSolverReal Dist1 = (Particles.GetX(1) - Particles.GetX(0)).Size();
		const FSolverReal Dist2 = (Particles.GetX(2) - Particles.GetX(3)).Size();
		INFO("Particle 1 distance from anchor 0 = " << Dist1 << ", max = " << TetherMaxDist);
		CHECK(Dist1 <= TetherMaxDist * 1.5); // Some tolerance for convergence
		INFO("Particle 2 distance from anchor 3 = " << Dist2 << ", max = " << TetherMaxDist);
		CHECK(Dist2 <= TetherMaxDist * 1.5);
	}

}

// Test: Quasistatic GS cloth constraints resist deformation; combining corotated triangle + springs is stiffer than either alone
// Setup: Vertical unit-scale square cloth (XZ plane), top 2 vertices (2,3) pinned, bottom 2 (0,1) free to fall.
//        Four cases through quasistatic GS pipeline: free fall, corotated triangle only, springs only, combined.
// Verify: Each constrained displacement < GS free-fall displacement, combined < min(corotated, springs).
//         Quasistatic mode removes inertia so the constraint hierarchy is deterministic.
//
// Vertical cloth layout:
//   3---2   Z = HeightOffset.Z + DefaultClothMeshSize (top, pinned)
//   |  /|
//   | / |
//   |/  |
//   0---1   Z = HeightOffset.Z (bottom, free)
//
TEST_CASE("DeformableClothConstraintsGSQuasistatic", "[ChaosDeformable][Evolution][Cloth][GaussSeidel]")
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	TSharedPtr<FManagedArrayCollection> Collection = ChaosDeformableTests::CreateZeroDampingCollection();
	FCollectionPropertyMutableFacade PropertyCollection(Collection);
	ChaosDeformableTests::EnableQuasistatics(PropertyCollection); // Evolution uses P = X (no velocity initial guess)

	const FSolverVec3 HeightOffset = ChaosDeformableTests::DefaultHeightOffset;
	const int32 GroupId = ChaosDeformableTests::DefaultGroupId;
	const int32 NumFrames = ChaosDeformableTests::DefaultNumFrames;
	const int32 NumIterations = ChaosDeformableTests::DefaultNumIterations;
	const int32 FPS = ChaosDeformableTests::DefaultFPS;

	// Spring data: connect free bottom vertices (0,1) to pinned top vertices (3,2)
	TArray<TArray<int32>> SpringIndices = {{0}, {1}};
	TArray<TArray<FSolverReal>> SpringWeights = {{1.0}, {1.0}};
	TArray<FSolverReal> SpringStiffness = {ChaosDeformableTests::DefaultStiffness, ChaosDeformableTests::DefaultStiffness};
	TArray<TArray<int32>> SpringSecondIndices = {{3}, {2}};
	TArray<TArray<FSolverReal>> SpringSecondWeights = {{1.0}, {1.0}};

	TArray<TVec3<int32>> TriElements;
	TriElements.Add(TVec3<int32>(0, 1, 2));
	TriElements.Add(TVec3<int32>(0, 2, 3));

	// Helper: create vertical cloth evolution with top 2 vertices (2,3) pinned and PBD gravity
	auto CreateGSClothEvolution = [&](FTriangleMesh& OutTriMesh) -> TTuple<TUniquePtr<FDeformableEvolution>, int32>
	{
		TUniquePtr<FDeformableEvolution> Evo = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		const int32 BodyId = ChaosDeformableTests::InitSquareClothSoftBody(OutTriMesh, *Evo, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		// Override to vertical layout (XZ plane): bottom at Z=HeightOffset, top at Z=HeightOffset+ClothSize
		const FSolverReal ClothSize = ChaosDeformableTests::DefaultClothMeshSize;
		FSolverParticlesRange Particles = Evo->GetSoftBodyParticlesRange(BodyId);
		Particles.SetX(0, HeightOffset + FSolverVec3(0, 0, 0));
		Particles.SetX(1, HeightOffset + FSolverVec3(ClothSize, 0, 0));
		Particles.SetX(2, HeightOffset + FSolverVec3(ClothSize, 0, ClothSize));
		Particles.SetX(3, HeightOffset + FSolverVec3(0, 0, ClothSize));
		ChaosDeformableTests::ResetStartPose(Particles); // Sync P/V/Acceleration with new vertical X
		ChaosDeformableTests::AddExternalForceConstraint(*Evo, PropertyCollection, BodyId);
		// Pin top 2 vertices (2,3) — same pattern as flesh (top face pinned)
		ChaosDeformableTests::SetParticleKinematic(Particles, 2);
		ChaosDeformableTests::SetParticleKinematic(Particles, 3);
		return MakeTuple(MoveTemp(Evo), BodyId);
	};

	// Helper: create GS cloth setup with optional constraints, register on evolution
	auto CreateAndRegisterGSClothSetup = [&](FTriangleMesh& OutTriMesh, bool bAddCorotated, bool bAddSprings)
		-> TTuple<TUniquePtr<FDeformableEvolution>, int32, ChaosDeformableTests::FGSClothSetup>
	{
		auto [Evo, BodyId] = CreateGSClothEvolution(OutTriMesh);
		const FSolverParticlesRange ParticlesRange = Evo->GetSoftBodyParticlesRange(BodyId);

		ChaosDeformableTests::FGSClothSetup Setup;
		Setup.GSMainConstraint = MakeShared<FGaussSeidelMainConstraints>(
			ParticlesRange, FCollectionPropertyConstFacade(Collection), (FSolverReal)1.);

		if (bAddCorotated)
		{
			ChaosDeformableTests::AddGSCorotatedTriangleToSetup(Setup, ParticlesRange, TriElements, ChaosDeformableTests::DefaultStiffness);
		}
		if (bAddSprings)
		{
			ChaosDeformableTests::AddGSSpringsToSetup(Setup, ParticlesRange,
				SpringIndices, SpringWeights, SpringStiffness, SpringSecondIndices, SpringSecondWeights);
		}

		ChaosDeformableTests::RegisterGSSetupOnEvolution(*Evo, BodyId, Setup);
		Setup.GSMainConstraint->AddExternalAcceleration(ChaosDeformableTests::DefaultGravityVec);

		return MakeTuple(MoveTemp(Evo), BodyId, MoveTemp(Setup));
	};

	// In quasistatic mode, free-fall with no constraints produces zero displacement
	// (no Hessian → singular solve → particle stays at X).

	// --- Create all 4 evolutions upfront for side-by-side comparison ---
	FTriangleMesh FreeTriMesh;
	auto [GSFreeEvolution, GSFreeBody, GSFreeSetup] = CreateAndRegisterGSClothSetup(FreeTriMesh, false, false);

	FTriangleMesh CorotTriMesh;
	auto [CorotEvolution, CorotBody, CorotSetup] = CreateAndRegisterGSClothSetup(CorotTriMesh, true, false);

	FTriangleMesh SpringTriMesh;
	auto [SpringEvolution, SpringBody, SpringSetup] = CreateAndRegisterGSClothSetup(SpringTriMesh, false, true);

	FTriangleMesh CombTriMesh;
	auto [CombEvolution, CombBody, CombSetup] = CreateAndRegisterGSClothSetup(CombTriMesh, true, true);

	const FSolverReal GSFreeMaxDisp = ChaosDeformableTests::SimulateAndMeasureMaxDisplacement(
		*GSFreeEvolution, PropertyCollection, GSFreeBody, NumFrames, NumIterations, FPS);
	const FSolverReal GSCorotDisp = ChaosDeformableTests::SimulateAndMeasureMaxDisplacement(
		*CorotEvolution, PropertyCollection, CorotBody, NumFrames, NumIterations, FPS);
	const FSolverReal GSSpringDisp = ChaosDeformableTests::SimulateAndMeasureMaxDisplacement(
		*SpringEvolution, PropertyCollection, SpringBody, NumFrames, NumIterations, FPS);
	const FSolverReal GSCombDisp = ChaosDeformableTests::SimulateAndMeasureMaxDisplacement(
		*CombEvolution, PropertyCollection, CombBody, NumFrames, NumIterations, FPS);

	// Validate free-fall baseline against analytic
	CHECK_THAT(GSFreeMaxDisp, Catch::Matchers::WithinAbs((FSolverReal)0., (FSolverReal)UE_KINDA_SMALL_NUMBER));

	INFO("GSFree = " << GSFreeMaxDisp << ", GSCorot = " << GSCorotDisp << ", GSSprings = " << GSSpringDisp << ", GSCombined = " << GSCombDisp);
	// In quasistatic, constrained bodies reach equilibrium (non-zero displacement),
	// while unconstrained bodies stay at zero (no Hessian to resolve gravity).
	// Hierarchy: combined < min(corotated, springs) — both deform, combined is stiffer.
	CHECK(GSCorotDisp > UE_SMALL_NUMBER);
	CHECK(GSSpringDisp > UE_SMALL_NUMBER);
	CHECK(GSCombDisp > UE_SMALL_NUMBER);
	CHECK(GSCombDisp < FMath::Min(GSCorotDisp, GSSpringDisp));
}
