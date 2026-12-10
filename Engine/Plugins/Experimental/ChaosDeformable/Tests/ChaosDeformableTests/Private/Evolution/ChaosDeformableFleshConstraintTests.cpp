// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHelpers.h"

// Test: XPBD flesh constraint types on a unit-scale cube tet mesh
// Setup: 8-vertex cube at DefaultHeightOffset, zero damping, 24 frames at 10 iterations
// Verify: Constraints reduce max displacement compared to shared free-fall baseline; combined < individual
TEST_CASE("DeformableFleshConstraints", "[ChaosDeformable][Evolution][Flesh]")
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

	// Analytic free-fall reference
	const FSolverVec3 FreeFallDisp = ChaosDeformableTests::AnalyticForwardEulerDisplacement();
	const FSolverReal FreeFallTol = FreeFallDisp.Size() * UE_KINDA_SMALL_NUMBER;

	// Shared free-fall baseline: cube with gravity, no constraints, no pinning
	TUniquePtr<FDeformableEvolution> FreeEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
	TArray<TVec4<int32>> FreeTetMesh;
	const int32 FreeBody = ChaosDeformableTests::InitCubeSoftBody(FreeTetMesh, *FreeEvolution, GroupId, ChaosDeformableTests::DefaultFleshMeshSize, HeightOffset);
	ChaosDeformableTests::AddExternalForceConstraint(*FreeEvolution, PropertyCollection, FreeBody);
	const TArray<FSolverVec3> FreeInitialPositions = ChaosDeformableTests::CopySoftBodyParticlePositions(*FreeEvolution, FreeBody);
	ChaosDeformableTests::AdvanceTime(*FreeEvolution, PropertyCollection, NumFrames, NumIterations, FPS);
	// Validate baseline against analytic (all particles unpinned, should match)
	const FSolverVec3 FreeDisp0 = FreeEvolution->GetSoftBodyParticlesRange(FreeBody).GetX(0) - FreeInitialPositions[0];
	CHECK((FreeDisp0 - FreeFallDisp).Size() < FreeFallTol);
	const FSolverReal FreeMaxDisp = ChaosDeformableTests::GetMaxDisplacement(*FreeEvolution, FreeBody, FreeInitialPositions);

	// Test: XPBD weak springs reduce displacement compared to unconstrained free fall
	// Setup: Cube with 8 weak springs (stiffness 1000) at rest positions, no pinning
	// Verify: Max displacement near zero (springs hold particles at rest); strictly less than free-fall baseline
	SECTION("XPBDWeakSprings")
	{
		TUniquePtr<FDeformableEvolution> SpringEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		TArray<TVec4<int32>> SpringTetMesh;
		const int32 SpringBody = ChaosDeformableTests::InitCubeSoftBody(SpringTetMesh, *SpringEvolution, GroupId, ChaosDeformableTests::DefaultFleshMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*SpringEvolution, PropertyCollection, SpringBody);

		// Each spring constrains one particle at its rest position
		TArray<TArray<int32>> Indices;
		TArray<TArray<FSolverReal>> Weights;
		TArray<FSolverReal> Stiffness;
		for (int32 ParticleIdx = 0; ParticleIdx < ChaosDeformableTests::NumCubeParticles; ++ParticleIdx)
		{
			Indices.Add({ParticleIdx});
			Weights.Add({1.0});
			Stiffness.Add(ChaosDeformableTests::DefaultStiffness);
		}

		ChaosDeformableTests::AddWeakSpringConstraint(*SpringEvolution, SpringBody, Indices, Weights, Stiffness);
		const TArray<FSolverVec3> SpringInitialPositions = ChaosDeformableTests::CopySoftBodyParticlePositions(*SpringEvolution, SpringBody);
		ChaosDeformableTests::AdvanceTime(*SpringEvolution, PropertyCollection, NumFrames, NumIterations, FPS);
		const FSolverReal SpringMaxDisp = ChaosDeformableTests::GetMaxDisplacement(*SpringEvolution, SpringBody, SpringInitialPositions);

		INFO("Free max displacement = " << FreeMaxDisp << ", Spring max displacement = " << SpringMaxDisp);
		// XPBD should hit target exactly (SpringMaxDisp = 0) if processed after external force, which it should be
		CHECK(SpringMaxDisp < UE_KINDA_SMALL_NUMBER);
		CHECK(SpringMaxDisp < FreeMaxDisp);
	}

	// Test: Corotated constraint resists deformation; adding weak springs makes it even stiffer
	// Setup: Three tiers — free fall (baseline) > corotated only > corotated + weak springs at rest positions
	// Verify: FreeMaxDisp > CorotDisp > CombinedDisp
	SECTION("XPBDCorotatedPlusWeak")
	{
		// --- Corotated only: pin vertex 0, corotated constraint ---
		TUniquePtr<FDeformableEvolution> CorotEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		TArray<TVec4<int32>> CorotTetMesh;
		const int32 CorotBody = ChaosDeformableTests::InitCubeSoftBody(CorotTetMesh, *CorotEvolution, GroupId, ChaosDeformableTests::DefaultFleshMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*CorotEvolution, PropertyCollection, CorotBody);
		ChaosDeformableTests::SetParticleKinematic(CorotEvolution->GetSoftBodyParticlesRange(CorotBody), 0);
		ChaosDeformableTests::AddCorotatedConstraint(*CorotEvolution, CorotBody, CorotTetMesh, /*Stiffness =*/ ChaosDeformableTests::DefaultStiffness);
		const TArray<FSolverVec3> CorotInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*CorotEvolution, CorotBody);
		ChaosDeformableTests::AdvanceTime(*CorotEvolution, PropertyCollection, NumFrames, NumIterations, FPS);
		const FSolverReal CorotDisp = ChaosDeformableTests::GetMaxDisplacement(*CorotEvolution, CorotBody, CorotInitial);

		// --- Corotated + weak springs: same setup plus position-target springs at rest positions ---
		TUniquePtr<FDeformableEvolution> CombEvolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		TArray<TVec4<int32>> CombTetMesh;
		const int32 CombBody = ChaosDeformableTests::InitCubeSoftBody(CombTetMesh, *CombEvolution, GroupId, ChaosDeformableTests::DefaultFleshMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*CombEvolution, PropertyCollection, CombBody);
		ChaosDeformableTests::SetParticleKinematic(CombEvolution->GetSoftBodyParticlesRange(CombBody), 0);
		ChaosDeformableTests::AddCorotatedConstraint(*CombEvolution, CombBody, CombTetMesh, /*Stiffness =*/ ChaosDeformableTests::DefaultStiffness);

		// Each spring constrains its own particle at rest position
		TArray<TArray<int32>> Indices;
		TArray<TArray<FSolverReal>> Weights;
		TArray<FSolverReal> Stiffness;
		for (int32 ParticleIdx = 0; ParticleIdx < ChaosDeformableTests::NumCubeParticles; ++ParticleIdx)
		{
			Indices.Add({ParticleIdx});
			Weights.Add({1.0});
			Stiffness.Add(ChaosDeformableTests::DefaultStiffness);
		}
		ChaosDeformableTests::AddWeakSpringConstraint(*CombEvolution, CombBody, Indices, Weights, Stiffness);

		const TArray<FSolverVec3> CombInitial = ChaosDeformableTests::CopySoftBodyParticlePositions(*CombEvolution, CombBody);
		ChaosDeformableTests::AdvanceTime(*CombEvolution, PropertyCollection, NumFrames, NumIterations, FPS);
		const FSolverReal CombDisp = ChaosDeformableTests::GetMaxDisplacement(*CombEvolution, CombBody, CombInitial);

		INFO("Free = " << FreeMaxDisp << ", Corotated = " << CorotDisp << ", Combined = " << CombDisp);
		CHECK(CorotDisp < FreeMaxDisp); // Corotated resists more than free fall
		CHECK(CombDisp < CorotDisp); // Adding springs makes it stiffer
	}

}

// Test: GS flesh constraints resist deformation; combining corotated + springs is stiffer than either alone
// Setup: Unit-scale cube, top 4 vertices pinned, gravity via PBD + quasistatic GS external acceleration.
//        Four cases through GS pipeline: free fall, corotated only, springs only, combined.
// Verify: Free fall displacement = 0, Each constrained displacement > 0, combined < min(corotated, springs)
//         Quasistatic mode removes inertia so the constraint hierarchy is deterministic.
TEST_CASE("DeformableFleshConstraintsGSQuasistatic", "[ChaosDeformable][Evolution][Flesh][GaussSeidel]")
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	TSharedPtr<FManagedArrayCollection> Collection = ChaosDeformableTests::CreateZeroDampingCollection();
	FCollectionPropertyMutableFacade PropertyCollection(Collection);
	ChaosDeformableTests::EnableQuasistatics(PropertyCollection); // Evolution uses P = X (no velocity initial guess)

	const FSolverVec3 HeightOffset = ChaosDeformableTests::DefaultHeightOffset;
	const int32 GroupId = ChaosDeformableTests::DefaultGroupId;
	const int32 NumFrames = ChaosDeformableTests::DefaultNumFrames;
	const int32 FPS = ChaosDeformableTests::DefaultFPS;

	// Spring data: bottom 4 vertices → top 4 vertices (GS springs need non-zero rest length)
	TArray<TArray<int32>> SpringIndices;
	TArray<TArray<FSolverReal>> SpringWeights;
	TArray<FSolverReal> SpringStiffness;
	TArray<TArray<int32>> SpringSecondIndices;
	TArray<TArray<FSolverReal>> SpringSecondWeights;
	for (int32 ParticleIdx = 0; ParticleIdx < 4; ++ParticleIdx)
	{
		SpringIndices.Add({ParticleIdx});
		SpringWeights.Add({1.0});
		SpringStiffness.Add(ChaosDeformableTests::DefaultStiffness);
		SpringSecondIndices.Add({ParticleIdx + 4});
		SpringSecondWeights.Add({1.0});
	}

	// Helper: create pinned cube evolution with PBD gravity
	auto CreateGSEvolution = [&](TArray<TVec4<int32>>& OutTetMesh) -> TTuple<TUniquePtr<FDeformableEvolution>, int32>
	{
		TUniquePtr<FDeformableEvolution> Evo = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);
		const int32 BodyId = ChaosDeformableTests::InitCubeSoftBody(OutTetMesh, *Evo, GroupId, ChaosDeformableTests::DefaultFleshMeshSize, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*Evo, PropertyCollection, BodyId);
		// Pin top 4 vertices (Z=1 face)
		FSolverParticlesRange Particles = Evo->GetSoftBodyParticlesRange(BodyId);
		for (int32 ParticleIdx = 4; ParticleIdx < ChaosDeformableTests::NumCubeParticles; ++ParticleIdx)
		{
			ChaosDeformableTests::SetParticleKinematic(Particles, ParticleIdx);
		}
		return MakeTuple(MoveTemp(Evo), BodyId);
	};

	// Helper: create GS flesh setup with optional constraints, register on evolution
	auto CreateAndRegisterGSSetup = [&](TArray<TVec4<int32>>& OutTetMesh, bool bAddCorotated, bool bAddSprings)
		-> TTuple<TUniquePtr<FDeformableEvolution>, int32, ChaosDeformableTests::FGSFleshSetup>
	{
		auto [Evo, BodyId] = CreateGSEvolution(OutTetMesh);
		const FSolverParticlesRange ParticlesRange = Evo->GetSoftBodyParticlesRange(BodyId);

		ChaosDeformableTests::FGSFleshSetup Setup;
		Setup.GSMainConstraint = MakeShared<FGaussSeidelMainConstraints>(
			ParticlesRange, FCollectionPropertyConstFacade(Collection), (FSolverReal)1.);

		if (bAddCorotated)
		{
			ChaosDeformableTests::AddGSCorotatedToSetup(Setup, ParticlesRange, OutTetMesh, /*Stiffness =*/ ChaosDeformableTests::DefaultStiffness);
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

	// --- 0. GS free fall (GSMain + gravity only, no constraints, same kinematic setup) ---
	TArray<TVec4<int32>> FreeTetMeshGS;
	auto [GSFreeEvolution, GSFreeBody, GSFreeSetup] = CreateAndRegisterGSSetup(FreeTetMeshGS, false, false);
	const FSolverReal GSFreeMaxDisp = ChaosDeformableTests::SimulateAndMeasureMaxDisplacement(
		*GSFreeEvolution, PropertyCollection, GSFreeBody, NumFrames, ChaosDeformableTests::DefaultNumIterations, FPS);

	// --- 1. GS Corotated only ---
	TArray<TVec4<int32>> CorotTetMesh;
	auto [CorotEvolution, CorotBody, CorotSetup] = CreateAndRegisterGSSetup(CorotTetMesh, true, false);
	const FSolverReal GSCorotDisp = ChaosDeformableTests::SimulateAndMeasureMaxDisplacement(
		*CorotEvolution, PropertyCollection, CorotBody, NumFrames, ChaosDeformableTests::DefaultNumIterations, FPS);

	// --- 2. GS Springs only ---
	TArray<TVec4<int32>> SpringTetMesh;
	auto [SpringEvolution, SpringBody, SpringSetup] = CreateAndRegisterGSSetup(SpringTetMesh, false, true);
	const FSolverReal GSSpringDisp = ChaosDeformableTests::SimulateAndMeasureMaxDisplacement(
		*SpringEvolution, PropertyCollection, SpringBody, NumFrames, ChaosDeformableTests::DefaultNumIterations, FPS);

	// --- 3. GS Corotated + Springs combined ---
	TArray<TVec4<int32>> CombTetMesh;
	auto [CombEvolution, CombBody, CombSetup] = CreateAndRegisterGSSetup(CombTetMesh, true, true);
	const FSolverReal GSCombDisp = ChaosDeformableTests::SimulateAndMeasureMaxDisplacement(
		*CombEvolution, PropertyCollection, CombBody, NumFrames, ChaosDeformableTests::DefaultNumIterations, FPS);

	// Validate: quasistatic free-fall with no constraints = zero displacement
	CHECK_THAT(GSFreeMaxDisp, Catch::Matchers::WithinAbs((FSolverReal)0., (FSolverReal)UE_KINDA_SMALL_NUMBER));
	// In quasistatic, constrained bodies reach equilibrium (non-zero displacement),
	// while unconstrained bodies stay at zero (no Hessian to resolve gravity).
	// Hierarchy: combined < min(corotated, springs) — both deform, combined is stiffer.
	CHECK(GSCorotDisp > UE_SMALL_NUMBER);
	CHECK(GSSpringDisp > UE_SMALL_NUMBER);
	CHECK(GSCombDisp > UE_SMALL_NUMBER);
	CHECK(GSCombDisp < FMath::Min(GSCorotDisp, GSSpringDisp));
}
