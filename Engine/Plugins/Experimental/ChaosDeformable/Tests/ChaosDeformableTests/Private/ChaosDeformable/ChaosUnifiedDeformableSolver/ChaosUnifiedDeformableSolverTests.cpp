// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/TriangleMesh.h"

namespace ChaosDeformableTests::Private
{
	// Unit square split along the 0-2 diagonal, see InitSquareClothSoftBody
	void InitSolverSquareParticles(Chaos::Softs::FUnifiedDeformableSolver& Solver, int32 ParticleRangeId, Chaos::FTriangleMesh& OutMesh)
	{
		using Chaos::Softs::FSolverVec3;
		TArrayView<FSolverVec3> Xs = Solver.GetParticleXsView(ParticleRangeId);
		Xs[0] = FSolverVec3(0.f, 0.f, 0.f);
		Xs[1] = FSolverVec3(1.f, 0.f, 0.f);
		Xs[2] = FSolverVec3(1.f, 1.f, 0.f);
		Xs[3] = FSolverVec3(0.f, 1.f, 0.f);
		TArray<Chaos::TVec3<int32>> Elements = { Chaos::TVec3<int32>(0, 1, 2), Chaos::TVec3<int32>(0, 2, 3) };
		OutMesh.Init(MoveTemp(Elements));
	}

	Chaos::Softs::FSolverReal SumMasses(const Chaos::Softs::FSolverParticlesRange& Particles)
	{
		Chaos::Softs::FSolverReal Sum = 0.f;
		for (int32 Index = 0; Index < Particles.Size(); ++Index)
		{
			Sum += Particles.M(Index);
		}
		return Sum;
	}

	bool AreInvMassesInSync(const Chaos::Softs::FSolverParticlesRange& Particles)
	{
		for (int32 Index = 0; Index < Particles.Size(); ++Index)
		{
			if (Particles.InvM(Index) != Particles.PAndInvM(Index).InvM)
			{
				return false;
			}
		}
		return true;
	}

	const auto NoKinematicParticles = [](int32) { return false; };
}

// Test: FUnifiedDeformableSolver frame gating, time keeping, LOD selection and gravity override
// Setup: Solver with its own config and no deformables
// Verify: Frames only advance on valid steps; Reset clears state; config driven properties are honored
TEST_CASE("UnifiedDeformableSolverStep", "[ChaosDeformable][Solver][unit]")
{
	using namespace ChaosDeformableTests;

	SECTION("FrameAdvancesOnPositiveDeltaTime")
	{
		FDeformableSolverTestScene Scene;
		Scene.Simulate(3);
		CHECK(Scene.GetFrame() == 3);
		CHECK_THAT(Scene.GetSolver().GetDeltaTime(), Catch::Matchers::WithinAbs(SolverTestDeltaTime, 1.e-6));
	}

	SECTION("ZeroDeltaTimeDoesNotAdvance")
	{
		FDeformableSolverTestScene Scene;
		Scene.Simulate(2, 0.f);
		CHECK(Scene.GetFrame() == 0);
		CHECK(Scene.GetSolver().GetTime() == 0.f);
	}

	SECTION("DisabledSolverDoesNotAdvance")
	{
		FDeformableSolverTestScene Scene;
		Scene.GameThreadAccess().SetEnableSolver(false);
		CHECK_FALSE(Scene.GameThreadAccess().GetEnableSolver());
		Scene.Simulate(2);
		CHECK(Scene.GetFrame() == 0);

		Scene.GameThreadAccess().SetEnableSolver(true);
		Scene.Simulate(1);
		CHECK(Scene.GetFrame() == 1);
	}

	SECTION("ZeroSubstepsDoesNotAdvance")
	{
		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(/*NumIterations =*/ 1, /*NumSubsteps =*/ 0) });
		Scene.Simulate(2);
		CHECK(Scene.GetFrame() == 0);
	}

	SECTION("SimulateSkipsWithZeroIterations")
	{
		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(/*NumIterations =*/ 0, /*NumSubsteps =*/ 1) });
		CHECK(Scene.GetSolver().GetNumIterations() == 0);
		Scene.Simulate(2);
		CHECK(Scene.GetFrame() == 0);
	}

	SECTION("TimeAccumulates")
	{
		FDeformableSolverTestScene Scene;
		Scene.Simulate(4);
		CHECK_THAT(Scene.GetSolver().GetTime(), Catch::Matchers::WithinRel(4.f * SolverTestDeltaTime, 1.e-4f));
	}

	SECTION("ResetClearsFrameAndTime")
	{
		FDeformableSolverTestScene Scene;
		Scene.Simulate(3);
		Scene.PhysicsThreadAccess().Reset(Chaos::Softs::FDeformableSolverProperties());
		CHECK(Scene.GetFrame() == 0);
		CHECK(Scene.GetSolver().GetTime() == 0.f);
	}

	SECTION("SolverLODClampsToConfig")
	{
		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(3, 1), MakeSolverPropertyCollection(7, 1) });
		Chaos::Softs::FUnifiedDeformableSolver& Solver = Scene.GetSolver();
		CHECK(Solver.GetNumIterations() == 3);

		Solver.SetSolverLOD(1);
		CHECK(Solver.GetSolverLOD() == 1);
		CHECK(Solver.GetNumIterations() == 7);

		Solver.SetSolverLOD(5);
		CHECK(Solver.GetSolverLOD() == 1);

		Solver.SetSolverLOD(-3);
		CHECK(Solver.GetSolverLOD() == 0);
	}

	SECTION("DefaultsWithoutProperties")
	{
		FDeformableSolverTestScene Scene({ MakeShared<FManagedArrayCollection>() });
		CHECK(Scene.GetSolver().GetNumIterations() == 1);
		CHECK(Scene.GetSolver().GetMaxNumIterations() == 10);
		CHECK(Scene.GetSolver().GetNumSubsteps() == 1);
	}

	SECTION("SolverGravityOverride")
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeSolverPropertyCollection();
		SetProperty(Collection, FName("UseSolverGravityOverride"), true);
		SetProperty(Collection, FName("SolverGravityOverride"), FVector3f(0.f, 0.f, -100.f));
		FDeformableSolverTestScene Scene({ Collection });
		Scene.Simulate(1);
		CHECK(Scene.GetSolver().GetGravity() == Chaos::Softs::FSolverVec3(0.f, 0.f, -100.f));
	}

	SECTION("NoGravityOverrideKeepsPushedGravity")
	{
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().SetGravity(Chaos::Softs::FSolverVec3(0.f, 0.f, -10.f));
		Scene.Simulate(1);
		CHECK(Scene.GetSolver().GetGravity() == Chaos::Softs::FSolverVec3(0.f, 0.f, -10.f));
	}

	SECTION("EmptyBoundsAtLocalSpaceLocation")
	{
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().SetLocalSpaceLocation(Chaos::FVec3(10., 20., 30.), /*bReset =*/ true);
		const FBoxSphereBounds Bounds = Scene.GetSolver().CalculateBounds();
		CHECK(Bounds.Origin == FVector(10., 20., 30.));
		CHECK(Bounds.SphereRadius == 0.);
	}

	SECTION("LocalSpaceResetFlags")
	{
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().SetLocalSpaceScale(2., /*bReset =*/ true);
		CHECK(Scene.GetSolver().GetLocalSpaceScale() == 2.);
	}
}

// Test: FUnifiedDeformableSolver particle mass modes on a raw particle range
// Setup: 4-particle unit square (2 triangles), plus an unreferenced 5th particle where noted
// Verify: Mass sums, density unit conversion, min mass clamp, kinematic predicate and InvM bookkeeping
TEST_CASE("UnifiedDeformableSolverParticleMass", "[ChaosDeformable][Solver][Mass][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverParticlesRange;
	using Chaos::Softs::FSolverReal;

	FDeformableSolverTestScene Scene;
	Chaos::Softs::FUnifiedDeformableSolver& Solver = Scene.GetSolver();
	Chaos::FTriangleMesh Mesh;

	SECTION("AddParticlesZeroReturnsNone")
	{
		CHECK(Solver.AddParticles(0, 0, Chaos::Softs::EDeformableType::None) == INDEX_NONE);
	}

	SECTION("TotalMassSumsToTotal")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, Chaos::Softs::EDeformableType::None);
		REQUIRE(RangeId != INDEX_NONE);
		InitSolverSquareParticles(Solver, RangeId, Mesh);
		Solver.SetParticleMassFromTotalMass(RangeId, 2.f, 0.f, Mesh, NoKinematicParticles);

		const FSolverParticlesRange Particles = Scene.GetEvolution().GetSoftBodyParticlesRange(RangeId);
		CHECK_THAT(SumMasses(Particles), Catch::Matchers::WithinRel(2.f, 1.e-5f));
		// Diagonal vertices touch both triangles, so they carry twice the mass of the others
		CHECK_THAT(Particles.M(0), Catch::Matchers::WithinRel(2.f / 3.f, 1.e-5f));
		CHECK_THAT(Particles.M(1), Catch::Matchers::WithinRel(1.f / 3.f, 1.e-5f));
		CHECK_THAT(Particles.InvM(1), Catch::Matchers::WithinRel(3.f, 1.e-5f));
		CHECK(AreInvMassesInSync(Particles));
	}

	SECTION("DensityConvertsCentimetersToMeters")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, Chaos::Softs::EDeformableType::None);
		InitSolverSquareParticles(Solver, RangeId, Mesh);
		// 1 cm^2 at 10000 kg/m^2 weighs 1 kg
		Solver.SetParticleMassFromDensity(RangeId, 10000.f, 0.f, Mesh, NoKinematicParticles);
		const FSolverParticlesRange Particles = Scene.GetEvolution().GetSoftBodyParticlesRange(RangeId);
		CHECK_THAT(SumMasses(Particles), Catch::Matchers::WithinRel(1.f, 1.e-5f));
	}

	SECTION("UniformMass")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, Chaos::Softs::EDeformableType::None);
		InitSolverSquareParticles(Solver, RangeId, Mesh);
		Solver.SetParticleMassUniform(RangeId, 0.5f, 0.f, Mesh, NoKinematicParticles);
		const FSolverParticlesRange Particles = Scene.GetEvolution().GetSoftBodyParticlesRange(RangeId);
		for (int32 Index = 0; Index < Particles.Size(); ++Index)
		{
			CHECK(Particles.M(Index) == 0.5f);
		}
		CHECK(AreInvMassesInSync(Particles));
	}

	SECTION("UniformMassMultipliers")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, Chaos::Softs::EDeformableType::None);
		InitSolverSquareParticles(Solver, RangeId, Mesh);
		const TArray<float> Multipliers = { 0.f, 1.f, 0.5f, 0.25f };
		Solver.SetParticleMassUniform(RangeId, FVector2f(1.f, 3.f), Multipliers, 0.f, Mesh, NoKinematicParticles);
		const FSolverParticlesRange Particles = Scene.GetEvolution().GetSoftBodyParticlesRange(RangeId);
		CHECK_THAT(Particles.M(0), Catch::Matchers::WithinAbs(1.f, 1.e-5f));
		CHECK_THAT(Particles.M(1), Catch::Matchers::WithinAbs(3.f, 1.e-5f));
		CHECK_THAT(Particles.M(2), Catch::Matchers::WithinAbs(2.f, 1.e-5f));
	}

	SECTION("MinPerParticleMassClamp")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, Chaos::Softs::EDeformableType::None);
		InitSolverSquareParticles(Solver, RangeId, Mesh);
		Solver.SetParticleMassUniform(RangeId, 0.01f, 0.1f, Mesh, NoKinematicParticles);
		const FSolverParticlesRange Particles = Scene.GetEvolution().GetSoftBodyParticlesRange(RangeId);
		CHECK(Particles.M(0) == 0.1f);
		CHECK_THAT(Particles.InvM(0), Catch::Matchers::WithinRel(10.f, 1.e-5f));
	}

	SECTION("KinematicPredicateZeroesInvMass")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, Chaos::Softs::EDeformableType::None);
		InitSolverSquareParticles(Solver, RangeId, Mesh);
		Solver.SetParticleMassUniform(RangeId, 1.f, 0.f, Mesh, [](int32 Index) { return Index == 0 || Index == 3; });
		const FSolverParticlesRange Particles = Scene.GetEvolution().GetSoftBodyParticlesRange(RangeId);
		CHECK(Particles.InvM(0) == 0.f);
		CHECK(Particles.InvM(1) == 1.f);
		CHECK(Particles.InvM(3) == 0.f);
		CHECK(Particles.M(0) == 1.f);
		CHECK(AreInvMassesInSync(Particles));
	}

	// Uses the cloth default min mass; FDeformableSimulationCloth never passes a min mass below UE_SMALL_NUMBER
	SECTION("UnreferencedParticleGetsMinMass")
	{
		constexpr float MinPerParticleMass = 0.0001f;
		const int32 RangeId = Solver.AddParticles(5, 0, Chaos::Softs::EDeformableType::None);
		InitSolverSquareParticles(Solver, RangeId, Mesh);
		Solver.SetParticleMassFromTotalMass(RangeId, 1.f, MinPerParticleMass, Mesh, NoKinematicParticles);
		const FSolverParticlesRange Particles = Scene.GetEvolution().GetSoftBodyParticlesRange(RangeId);
		INFO("Unreferenced particle M = " << Particles.M(4) << ", InvM = " << Particles.InvM(4));
		CHECK(Particles.M(4) == MinPerParticleMass);
		CHECK(FMath::IsFinite(Particles.InvM(4)));
		CHECK(AreInvMassesInSync(Particles));
	}

	SECTION("ResetStartPoseCopiesAnimationPositions")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, Chaos::Softs::EDeformableType::None);
		TArrayView<Chaos::Softs::FSolverVec3> AnimationPositions = Solver.GetAnimationPositionsView(RangeId);
		for (int32 Index = 0; Index < AnimationPositions.Num(); ++Index)
		{
			AnimationPositions[Index] = Chaos::Softs::FSolverVec3((FSolverReal)Index, 0.f, 5.f);
		}
		Solver.GetParticleVsView(RangeId)[2] = Chaos::Softs::FSolverVec3(1.f);
		Solver.ResetStartPose(RangeId, 4);

		for (int32 Index = 0; Index < 4; ++Index)
		{
			CHECK(Solver.GetParticleXsView(RangeId)[Index] == AnimationPositions[Index]);
			CHECK(Solver.GetParticlePandInvMsView(RangeId)[Index].P == AnimationPositions[Index]);
			CHECK(Solver.GetOldAnimationPositionsView(RangeId)[Index] == AnimationPositions[Index]);
			CHECK(Solver.GetParticleVsView(RangeId)[Index] == Chaos::Softs::FSolverVec3(0.f));
		}
	}
}
