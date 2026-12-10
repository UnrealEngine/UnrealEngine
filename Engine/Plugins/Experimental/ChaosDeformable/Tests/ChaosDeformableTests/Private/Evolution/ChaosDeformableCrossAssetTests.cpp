// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHelpers.h"

// Test: XPBD cross-asset constraints between soft bodies in the same group
// Setup: Various body pairs (cloth+cube, single particles) with cross-asset springs, repulsion, and group isolation
// Verify: Springs keep bodies connected; repulsion separates close particles; groups remain independent
TEST_CASE("DeformableCrossAssetXPBD", "[ChaosDeformable][Evolution][CrossAsset]")
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	TSharedPtr<FManagedArrayCollection> Collection = ChaosDeformableTests::CreateZeroDampingCollection();
	FCollectionPropertyMutableFacade PropertyCollection(Collection);

	const FSolverVec3 HeightOffset = ChaosDeformableTests::DefaultHeightOffset;
	const int32 NumFrames = ChaosDeformableTests::DefaultNumFrames;
	const int32 NumIterations = ChaosDeformableTests::DefaultNumIterations;
	const int32 FPS = ChaosDeformableTests::DefaultFPS;

	// Test: XPBD cross-asset spring transmits force — cube hangs from pinned cloth via spring
	// Setup: Cloth pinned at vertex 0 + edge length. Cube (no pin) nearby with corotated. Both have gravity.
	//        Baseline: no spring — cube freefalls matching analytic. With spring: cube held, displacement < freefall.
	// Verify: Baseline matches FreeFallDisp; with spring, cube displacement < freefall and bodies stay close.
	SECTION("StaticSpring")
	{
		const int32 GroupId = ChaosDeformableTests::DefaultGroupId;
		const FSolverVec3 CubeOffset(2, 0, 0);
		const FSolverVec3 FreeFallDisp = ChaosDeformableTests::AnalyticForwardEulerDisplacement();
		const FSolverReal FreeFallTol = FreeFallDisp.Size() * UE_KINDA_SMALL_NUMBER;

		// Cross-asset spring data: cloth particle 1 (nearest to cube) → cube particle 0 (nearest to cloth)
		TArray<TArray<int32>> SourceIndices = {{1}};
		TArray<TArray<FSolverReal>> SourceWeights = {{1.0}};
		TArray<FSolverReal> Stiffness = {ChaosDeformableTests::DefaultStiffness};
		TArray<TArray<int32>> TargetIndices = {{0}};
		TArray<TArray<FSolverReal>> TargetWeights = {{1.0}};

		// Helper: create the common cloth + cube setup
		auto CreateSetup = [&](bool bAddSpring)
			-> TTuple<TUniquePtr<FDeformableEvolution>, int32, int32>
		{
			TUniquePtr<FDeformableEvolution> Evo = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

			FTriangleMesh ClothTriMesh;
			const int32 ClothBody = ChaosDeformableTests::InitSquareClothSoftBody(ClothTriMesh, *Evo, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
			ChaosDeformableTests::AddExternalForceConstraint(*Evo, PropertyCollection, ClothBody);
			ChaosDeformableTests::AddEdgeLengthConstraint(*Evo, ClothBody, ClothTriMesh, ChaosDeformableTests::DefaultStiffness);
			ChaosDeformableTests::SetParticleKinematic(Evo->GetSoftBodyParticlesRange(ClothBody), 0);

			TArray<TVec4<int32>> TetMesh;
			const int32 CubeBody = ChaosDeformableTests::InitCubeSoftBody(TetMesh, *Evo, GroupId, ChaosDeformableTests::DefaultFleshMeshSize, HeightOffset + CubeOffset);
			ChaosDeformableTests::AddExternalForceConstraint(*Evo, PropertyCollection, CubeBody);
			ChaosDeformableTests::AddCorotatedConstraint(*Evo, CubeBody, TetMesh, ChaosDeformableTests::DefaultStiffness);
			// Cube has NO kinematic pin — entirely free

			if (bAddSpring)
			{
				ChaosDeformableTests::AddXPBDCrossAssetSpring(*Evo, ClothBody, CubeBody,
					SourceIndices, SourceWeights, Stiffness, TargetIndices, TargetWeights);
			}

			return MakeTuple(MoveTemp(Evo), ClothBody, CubeBody);
		};

		// --- Baseline: no spring, cube freefalls ---
		{
			auto [Evo, ClothBody, CubeBody] = CreateSetup(/*bAddSpring =*/ false);
			const TArray<FSolverVec3> CubeInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evo, CubeBody);
			ChaosDeformableTests::AdvanceTime(*Evo, PropertyCollection, NumFrames, NumIterations, FPS);

			const FSolverVec3 CubeDisp = Evo->GetSoftBodyParticlesRange(CubeBody).GetX(0) - CubeInitial[0];
			INFO("Baseline (no spring): cube disp = " << CubeDisp.Size() << ", expected freefall = " << FreeFallDisp.Size());
			CHECK((CubeDisp - FreeFallDisp).Size() < FreeFallTol);
		}

		// --- With spring: cube held by cloth ---
		{
			auto [Evo, ClothBody, CubeBody] = CreateSetup(/*bAddSpring =*/ true);
			const TArray<FSolverVec3> CubeInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evo, CubeBody);
			ChaosDeformableTests::AdvanceTime(*Evo, PropertyCollection, NumFrames, NumIterations, FPS);

			const FSolverVec3 CubeDisp = Evo->GetSoftBodyParticlesRange(CubeBody).GetX(0) - CubeInitial[0];
			const FSolverReal MinDist = ChaosDeformableTests::GetMinInterBodyDistance(*Evo, ClothBody, CubeBody);
			INFO("With spring: cube disp = " << CubeDisp.Size() << ", freefall = " << FreeFallDisp.Size() << ", min inter-body dist = " << MinDist);
			CHECK(CubeDisp.Size() < FreeFallDisp.Size());  // Spring held the cube — less displacement than freefall
			CHECK(MinDist < CubeOffset.Size() * (FSolverReal)2.);  // Bodies stay reasonably close
		}
	}

	// Test: XPBD cross-asset repulsion pushes close particles apart
	// Setup: Two single particles 1 unit apart, repulsion radius 5, no gravity
	// Verify: Final distance >= repulsion radius
	SECTION("Repulsion")
	{
		const int32 GroupId = 0;
		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

		// Two single particles close together
		const FSolverReal RepulsionRadius = 5.0;
		const FSolverVec3 Pos0(0, 0, 100);
		const FSolverVec3 Pos1(1, 0, 100); // Only 1 unit apart, < RepulsionRadius

		const int32 Body0 = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, Pos0);
		const int32 Body1 = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, Pos1);
		// No gravity - only repulsion force

		// Repulsion spring between the two particles
		TArray<TArray<int32>> SourceIndices = {{0}};
		TArray<TArray<FSolverReal>> SourceWeights = {{1.0}};
		TArray<FSolverReal> Stiffness = {ChaosDeformableTests::DefaultStiffness};
		TArray<TArray<int32>> TargetIndices = {{0}};
		TArray<TArray<FSolverReal>> TargetWeights = {{1.0}};
		TArray<FSolverReal> Radii = {RepulsionRadius};

		ChaosDeformableTests::AddXPBDCrossAssetRepulsion(*Evolution, Body0, Body1,
			SourceIndices, SourceWeights, Stiffness, TargetIndices, TargetWeights, Radii);

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, NumIterations, FPS);

		// Verify: particles should have separated to at least the repulsion radius
		const FSolverReal FinalDist = ChaosDeformableTests::GetMinInterBodyDistance(*Evolution, Body0, Body1);
		INFO("Final distance = " << FinalDist << ", repulsion radius = " << RepulsionRadius);
		CHECK(FinalDist >= RepulsionRadius - RepulsionRadius * UE_KINDA_SMALL_NUMBER);
	}

	// Test: Unconnected body in the same group falls independently of cross-asset-coupled bodies
	// Setup: All in group 0. Cloth A (pinned) + cube B (no pin) with cross-asset spring. Cloth C has no spring link.
	// Verify: B is held by spring (disp < freefall); C freefalls matching AnalyticForwardEulerDisplacement.
	SECTION("UnconnectedBodyIndependent")
	{
		const int32 GroupId = ChaosDeformableTests::DefaultGroupId;
		const FSolverVec3 FreeFallDisp = ChaosDeformableTests::AnalyticForwardEulerDisplacement();
		const FSolverReal FreeFallTol = FreeFallDisp.Size() * UE_KINDA_SMALL_NUMBER;

		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

		// Cloth A: pinned at vertex 0, edge-length holds cloth together
		FTriangleMesh ClothAMesh;
		const int32 ClothA = ChaosDeformableTests::InitSquareClothSoftBody(ClothAMesh, *Evolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, ClothA);
		ChaosDeformableTests::AddEdgeLengthConstraint(*Evolution, ClothA, ClothAMesh, ChaosDeformableTests::DefaultStiffness);
		ChaosDeformableTests::SetParticleKinematic(Evolution->GetSoftBodyParticlesRange(ClothA), 0);

		// Cube B: no pin, connected to cloth A via spring
		TArray<TVec4<int32>> TetMesh;
		const FSolverVec3 CubeOffset(2, 0, 0);
		const int32 CubeB = ChaosDeformableTests::InitCubeSoftBody(TetMesh, *Evolution, GroupId, ChaosDeformableTests::DefaultFleshMeshSize, HeightOffset + CubeOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, CubeB);
		ChaosDeformableTests::AddCorotatedConstraint(*Evolution, CubeB, TetMesh, ChaosDeformableTests::DefaultStiffness);

		TArray<TArray<int32>> SpringSourceIndices = {{1}};
		TArray<TArray<FSolverReal>> SpringSourceWeights = {{1.0}};
		TArray<FSolverReal> SpringStiffness= {ChaosDeformableTests::DefaultStiffness};
		TArray<TArray<int32>> SpringTargetIndices = {{0}};
		TArray<TArray<FSolverReal>> SpringTargetWeights = {{1.0}};
		ChaosDeformableTests::AddXPBDCrossAssetSpring(*Evolution, ClothA, CubeB,
			SpringSourceIndices, SpringSourceWeights, SpringStiffness, SpringTargetIndices, SpringTargetWeights);

		// Cloth C: same group, no cross-asset link — should freefall independently
		FTriangleMesh ClothCMesh;
		const int32 ClothC = ChaosDeformableTests::InitSquareClothSoftBody(ClothCMesh, *Evolution, GroupId, ChaosDeformableTests::DefaultClothMeshSize, HeightOffset + FSolverVec3(10, 0, 0));
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, ClothC);

		const TArray<FSolverVec3> CubeBInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evolution, CubeB);
		const TArray<FSolverVec3> ClothCInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evolution, ClothC);

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, NumIterations, FPS);

		// Cube B should be held by the spring — displacement less than freefall
		const FSolverVec3 CubeBDisp = Evolution->GetSoftBodyParticlesRange(CubeB).GetX(0) - CubeBInitial[0];
		INFO("Cube B disp = " << CubeBDisp.Size() << ", freefall = " << FreeFallDisp.Size());
		CHECK(CubeBDisp.Size() < FreeFallDisp.Size());  // Spring held cube B — less displacement than freefall

		// Cloth C should freefall — no cross-asset link despite being in the same group
		const FSolverVec3 ClothCDisp = Evolution->GetSoftBodyParticlesRange(ClothC).GetX(0) - ClothCInitial[0];
		INFO("Cloth C disp = " << ClothCDisp.Size() << ", expected freefall = " << FreeFallDisp.Size());
		CHECK((ClothCDisp - FreeFallDisp).Size() < FreeFallTol);
	}
}

// Test: Gauss-Seidel cross-asset constraints (spring, anisotropic, zero-rest-length, repulsion)
// Setup: Cube or single-particle body pairs with GS main constraints and cross-asset GS springs
// Verify: Connected bodies stay bounded; anisotropic does not explode; zero-rest-length converges; repulsion separates
TEST_CASE("DeformableCrossAssetGS", "[ChaosDeformable][Evolution][CrossAsset][GaussSeidel]")
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	TSharedPtr<FManagedArrayCollection> Collection = ChaosDeformableTests::CreateZeroDampingCollection();
	FCollectionPropertyMutableFacade PropertyCollection(Collection);

	const FSolverVec3 HeightOffset = ChaosDeformableTests::DefaultHeightOffset;
	const int32 GroupId = ChaosDeformableTests::DefaultGroupId;
	const int32 NumFrames = ChaosDeformableTests::DefaultNumFrames;
	const int32 FPS = ChaosDeformableTests::DefaultFPS;

	// Test: GS isotropic and anisotropic cross-asset springs — cube B hangs from pinned cube A
	// Setup: Cube A pinned at vertex 0 with GS corotated + gravity. Cube B (no pin) with GS corotated + gravity.
	//        Baseline: no spring, B freefalls.
	//        Isotropic: single-vertex spring A:1 → B:0, resists all directions equally.
	//        Anisotropic: triangle-face spring A:{0,1,3} → B:0, normal ≈ (0,0,-1) from bottom face.
	//          Only resists Z displacement (along normal); tangential (X/Y) is unconstrained.
	// Verify: Baseline matches freefall. Isotropic: B displacement < freefall.
	//         Anisotropic: B Z-displacement reduced vs freefall (normal resists gravity direction).
	SECTION("IsotropicAndAnisotropicSpring")
	{
		const FSolverVec3 CubeOffset(2, 0, 0);
		const FSolverVec3 FreeFallDisp = ChaosDeformableTests::AnalyticForwardEulerDisplacement();
		const FSolverReal FreeFallTol = FreeFallDisp.Size() * UE_KINDA_SMALL_NUMBER;

		// Helper: create two-cube base setup (no spring yet)
		struct FGSTwoCubeSetup
		{
			TUniquePtr<FDeformableEvolution> Evo;
			int32 BodyA;
			int32 BodyB;
			ChaosDeformableTests::FGSFleshSetup SetupA;
			ChaosDeformableTests::FGSFleshSetup SetupB;
		};

		auto CreateGSBase = [&]() -> FGSTwoCubeSetup
		{
			FGSTwoCubeSetup S;
			S.Evo = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

			TArray<TVec4<int32>> TetMeshA;
			S.BodyA = ChaosDeformableTests::InitCubeSoftBody(TetMeshA, *S.Evo, GroupId, ChaosDeformableTests::DefaultFleshMeshSize, HeightOffset);
			ChaosDeformableTests::AddExternalForceConstraint(*S.Evo, PropertyCollection, S.BodyA);
			ChaosDeformableTests::SetParticleKinematic(S.Evo->GetSoftBodyParticlesRange(S.BodyA), 0);

			TArray<TVec4<int32>> TetMeshB;
			S.BodyB = ChaosDeformableTests::InitCubeSoftBody(TetMeshB, *S.Evo, GroupId, ChaosDeformableTests::DefaultFleshMeshSize, HeightOffset + CubeOffset);
			ChaosDeformableTests::AddExternalForceConstraint(*S.Evo, PropertyCollection, S.BodyB);
			// Body B has NO kinematic pin

			S.SetupA = ChaosDeformableTests::AddGSCorotatedConstraint(*S.Evo, S.BodyA, TetMeshA, ChaosDeformableTests::DefaultStiffness);
			S.SetupB = ChaosDeformableTests::AddGSCorotatedConstraint(*S.Evo, S.BodyB, TetMeshB, ChaosDeformableTests::DefaultStiffness);
			S.SetupA.GSMainConstraint->AddExternalAcceleration(ChaosDeformableTests::DefaultGravityVec);
			S.SetupB.GSMainConstraint->AddExternalAcceleration(ChaosDeformableTests::DefaultGravityVec);

			return S;
		};

		// --- Baseline: no spring, B freefalls ---
		{
			FGSTwoCubeSetup S = CreateGSBase();
			const TArray<FSolverVec3> BInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*S.Evo, S.BodyB);
			ChaosDeformableTests::AdvanceTime(*S.Evo, PropertyCollection, NumFrames, ChaosDeformableTests::DefaultNumIterations, FPS);

			const FSolverVec3 BDisp = S.Evo->GetSoftBodyParticlesRange(S.BodyB).GetX(0) - BInitial[0];
			INFO("Baseline (no spring): B disp = " << BDisp.Size() << ", expected freefall = " << FreeFallDisp.Size());
			CHECK((BDisp - FreeFallDisp).Size() < FreeFallTol);
		}

		// --- Isotropic spring: single-vertex A:1 → B:0, resists all directions ---
		{
			FGSTwoCubeSetup S = CreateGSBase();

			TArray<TArray<int32>> SpringSourceIndices = {{1}};
			TArray<TArray<FSolverReal>> SpringSourceWeights = {{1.0}};
			TArray<FSolverReal> SpringStiffness= {ChaosDeformableTests::DefaultStiffness};
			TArray<TArray<int32>> SpringTargetIndices = {{0}};
			TArray<TArray<FSolverReal>> SpringTargetWeights = {{1.0}};
			ChaosDeformableTests::AddGSCrossAssetSpring(*S.Evo, S.BodyA, S.BodyB,
				SpringSourceIndices, SpringSourceWeights, SpringStiffness, SpringTargetIndices, SpringTargetWeights,
				S.SetupA.GSMainConstraint, S.SetupB.GSMainConstraint,
				/*bIsAnisotropic =*/ false, /*bIsZeroRestLength =*/ false);

			const TArray<FSolverVec3> BInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*S.Evo, S.BodyB);
			ChaosDeformableTests::AdvanceTime(*S.Evo, PropertyCollection, NumFrames, ChaosDeformableTests::DefaultNumIterations, FPS);

			const FSolverVec3 BDisp = S.Evo->GetSoftBodyParticlesRange(S.BodyB).GetX(0) - BInitial[0];
			INFO("Isotropic: B disp = " << BDisp.Size() << ", freefall = " << FreeFallDisp.Size());
			CHECK(BDisp.Size() < FreeFallDisp.Size());
		}

		// --- Anisotropic spring: source is triangle face A:{0,1,3} (bottom face, normal ≈ Z) → B:0 ---
		// UpdateTriangleNormal needs 3 source indices to compute a face normal.
		// Cube bottom face vertices: 0=(0,0,0), 1=(1,0,0), 3=(0,1,0) → normal = cross(3-0, 1-0) = (0,0,1) or (0,0,-1)
		// This normal is roughly aligned with gravity, so the spring resists Z-displacement.
		{
			FGSTwoCubeSetup S = CreateGSBase();

			// 3 source indices form a triangle → gives UpdateTriangleNormal a real face normal
			TArray<TArray<int32>> SpringSourceIndices = {{0, 1, 3}};
			TArray<TArray<FSolverReal>> SpringSourceWeights = {{1.f / 3.f, 1.f / 3.f, 1.f / 3.f}};  // Barycentric center
			TArray<FSolverReal> SpringStiffness= {ChaosDeformableTests::DefaultStiffness};
			TArray<TArray<int32>> SpringTargetIndices = {{0}};
			TArray<TArray<FSolverReal>> SpringTargetWeights = {{1.0}};
			ChaosDeformableTests::AddGSCrossAssetSpring(*S.Evo, S.BodyA, S.BodyB,
				SpringSourceIndices, SpringSourceWeights, SpringStiffness, SpringTargetIndices, SpringTargetWeights,
				S.SetupA.GSMainConstraint, S.SetupB.GSMainConstraint,
				/*bIsAnisotropic =*/ true, /*bIsZeroRestLength =*/ false);

			const TArray<FSolverVec3> BInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*S.Evo, S.BodyB);
			ChaosDeformableTests::AdvanceTime(*S.Evo, PropertyCollection, NumFrames, ChaosDeformableTests::DefaultNumIterations, FPS);

			const FSolverVec3 BDisp = S.Evo->GetSoftBodyParticlesRange(S.BodyB).GetX(0) - BInitial[0];
			INFO("Anisotropic: B disp = (" << BDisp.X << ", " << BDisp.Y << ", " << BDisp.Z << "), freefall Z = " << FreeFallDisp.Z);
			// Anisotropic normal ≈ Z axis → resists Z displacement
			CHECK(FMath::Abs(BDisp.Z) < FMath::Abs(FreeFallDisp.Z));
		}
	}

	// Test: GS zero-rest-length cross-asset spring causes particles to converge
	// Setup: Two single particles 5 units apart, no gravity, GS main + zero-rest-length cross-asset spring
	// Verify: Final inter-body distance is less than initial distance
	SECTION("ZeroRestLengthSpring")
	{
		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

		// Two single particles
		const int32 BodyA = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, HeightOffset);
		const int32 BodyB = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, HeightOffset + FSolverVec3(5, 0, 0));
		// No gravity, no external forces

		// Setup minimal GS main constraints
		TSharedPtr<FGaussSeidelMainConstraints> GSMainA = MakeShared<FGaussSeidelMainConstraints>(
			Evolution->GetSoftBodyParticlesRange(BodyA));
		TSharedPtr<FGaussSeidelMainConstraints> GSMainB = MakeShared<FGaussSeidelMainConstraints>(
			Evolution->GetSoftBodyParticlesRange(BodyB));

		// Register GS main on evolution
		{
			Evolution->AddPostInitialGuessParallelInit(BodyA,
				[GSMainA](const FSolverParticlesRange& P, const FSolverReal Dt, const ESolverMode SM)
				{
					if ((SM & ESolverMode::PBD) != ESolverMode::None) { GSMainA->Init(Dt, P); }
				});
			Evolution->AddPerIterationPBDConstraintRule(BodyA,
				[GSMainA](FSolverParticlesRange& P, const FSolverReal Dt) { GSMainA->Apply(P, Dt); });
		}
		{
			Evolution->AddPostInitialGuessParallelInit(BodyB,
				[GSMainB](const FSolverParticlesRange& P, const FSolverReal Dt, const ESolverMode SM)
				{
					if ((SM & ESolverMode::PBD) != ESolverMode::None) { GSMainB->Init(Dt, P); }
				});
			Evolution->AddPerIterationPBDConstraintRule(BodyB,
				[GSMainB](FSolverParticlesRange& P, const FSolverReal Dt) { GSMainB->Apply(P, Dt); });
		}

		TArray<TArray<int32>> SpringSourceIndices = {{0}};
		TArray<TArray<FSolverReal>> SpringSourceWeights = {{1.0}};
		TArray<FSolverReal> SpringStiffness= {ChaosDeformableTests::DefaultStiffness};
		TArray<TArray<int32>> SpringTargetIndices = {{0}};
		TArray<TArray<FSolverReal>> SpringTargetWeights = {{1.0}};

		ChaosDeformableTests::AddGSCrossAssetSpring(*Evolution, BodyA, BodyB,
			SpringSourceIndices, SpringSourceWeights, SpringStiffness, SpringTargetIndices, SpringTargetWeights,
			GSMainA, GSMainB,
			/*bIsAnisotropic =*/ false, /*bIsZeroRestLength =*/ true);

		const FSolverReal InitialDist = ChaosDeformableTests::GetMinInterBodyDistance(*Evolution, BodyA, BodyB);
		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, ChaosDeformableTests::DefaultNumIterations, FPS);
		const FSolverReal FinalDist = ChaosDeformableTests::GetMinInterBodyDistance(*Evolution, BodyA, BodyB);

		INFO("Zero-rest-length: initial dist = " << InitialDist << ", final dist = " << FinalDist);
		CHECK(FinalDist < InitialDist); // Should converge
	}

	// Test: GS cross-asset repulsion separates close particles
	// Setup: Two single particles 1 unit apart, repulsion radius 5, no gravity, GS main constraints
	// Verify: Final distance >= repulsion radius
	SECTION("Repulsion")
	{
		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

		const FSolverReal RepulsionR = 5.0;
		const int32 BodyA = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, HeightOffset);
		const int32 BodyB = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, HeightOffset + FSolverVec3(1, 0, 0)); // 1 apart < R

		// Setup minimal GS main constraints
		TSharedPtr<FGaussSeidelMainConstraints> GSMainA = MakeShared<FGaussSeidelMainConstraints>(
			Evolution->GetSoftBodyParticlesRange(BodyA));
		TSharedPtr<FGaussSeidelMainConstraints> GSMainB = MakeShared<FGaussSeidelMainConstraints>(
			Evolution->GetSoftBodyParticlesRange(BodyB));

		// Register GS main on evolution
		{
			Evolution->AddPostInitialGuessParallelInit(BodyA,
				[GSMainA](const FSolverParticlesRange& P, const FSolverReal Dt, const ESolverMode SM)
				{
					if ((SM & ESolverMode::PBD) != ESolverMode::None) { GSMainA->Init(Dt, P); }
				});
			Evolution->AddPerIterationPBDConstraintRule(BodyA,
				[GSMainA](FSolverParticlesRange& P, const FSolverReal Dt) { GSMainA->Apply(P, Dt); });
		}
		{
			Evolution->AddPostInitialGuessParallelInit(BodyB,
				[GSMainB](const FSolverParticlesRange& P, const FSolverReal Dt, const ESolverMode SM)
				{
					if ((SM & ESolverMode::PBD) != ESolverMode::None) { GSMainB->Init(Dt, P); }
				});
			Evolution->AddPerIterationPBDConstraintRule(BodyB,
				[GSMainB](FSolverParticlesRange& P, const FSolverReal Dt) { GSMainB->Apply(P, Dt); });
		}

		TArray<TArray<int32>> SpringSourceIndices = {{0}};
		TArray<TArray<FSolverReal>> SpringSourceWeights = {{1.0}};
		TArray<FSolverReal> SpringStiffness= {ChaosDeformableTests::DefaultStiffness};
		TArray<TArray<int32>> SpringTargetIndices = {{0}};
		TArray<TArray<FSolverReal>> SpringTargetWeights = {{1.0}};
		TArray<float> RepRadii = {(float)RepulsionR};

		ChaosDeformableTests::AddGSCrossAssetRepulsion(*Evolution, BodyA, BodyB,
			SpringSourceIndices, SpringSourceWeights, SpringStiffness, SpringTargetIndices, SpringTargetWeights, RepRadii,
			GSMainA, GSMainB);

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, NumFrames, ChaosDeformableTests::DefaultNumIterations, FPS);

		const FSolverReal FinalDist = ChaosDeformableTests::GetMinInterBodyDistance(*Evolution, BodyA, BodyB);
		INFO("GS Repulsion: final dist = " << FinalDist << ", repulsion radius = " << RepulsionR);
		CHECK(FinalDist >= RepulsionR - RepulsionR * UE_KINDA_SMALL_NUMBER);
	}
}
