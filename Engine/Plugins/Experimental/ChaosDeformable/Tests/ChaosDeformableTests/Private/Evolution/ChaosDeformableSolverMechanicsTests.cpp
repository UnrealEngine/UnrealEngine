// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHelpers.h"

// Test: Core solver mechanics - no-force stationarity, group independence, activation, add/remove, damping, substeps
// Setup: Single particles with varying solver configurations, zero damping unless testing damping
// Verify: No-force particles stay put; groups are independent; deactivation pauses sim; slot recycling works;
//         all free-fall displacements match AnalyticForwardEulerDisplacement; damping reduces displacement
TEST_CASE("DeformableSolverMechanics", "[ChaosDeformable][Evolution][Lifecycle]")
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	TSharedPtr<FManagedArrayCollection> Collection = ChaosDeformableTests::CreateZeroDampingCollection();
	FCollectionPropertyMutableFacade PropertyCollection(Collection);

	const FSolverVec3 HeightOffset = ChaosDeformableTests::DefaultHeightOffset;

	// Shared free-fall baseline: expected displacement and tolerance for DefaultNumFrames
	const FSolverVec3 FreeFallDisp = ChaosDeformableTests::AnalyticForwardEulerDisplacement();
	const FSolverReal FreeFallTol = FreeFallDisp.Size() * UE_KINDA_SMALL_NUMBER;

	// Test: Particle with no external force rules remains stationary
	// Setup: Single particle, no external force constraint registered
	// Verify: Particle does not move (Acceleration must be zero-initialized, not garbage)
	SECTION("NoExternalForceStatic")
	{
		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

		const int32 SoftBodyId = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, ChaosDeformableTests::DefaultGroupId, HeightOffset);
		// Intentionally no AddExternalForceConstraint

		const TArray<FSolverVec3> InitialPositions = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evolution, SoftBodyId);
		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, ChaosDeformableTests::DefaultNumFrames);

		const TArray<FSolverVec3> PostPositions = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evolution, SoftBodyId);
		INFO("Particle with no external forces should not move. Displacement = " << (PostPositions[0] - InitialPositions[0]).Size());
		CHECK_THAT((PostPositions[0] - InitialPositions[0]).Size(), Catch::Matchers::WithinAbs(0.0, (FSolverReal)UE_KINDA_SMALL_NUMBER));
	}

	// Test: Soft bodies in different groups simulate independently
	// Setup: Group 0 particle has gravity; Group 1 particle has no external force
	// Verify: Group 0 displacement matches AnalyticForwardEulerDisplacement; Group 1 displacement is zero
	SECTION("MultiGroupIndependence")
	{
		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

		// Group 0: particle with gravity
		const int32 Group0 = 0;
		const int32 Body0 = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, Group0, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, Body0);

		// Group 1: particle without gravity (no external force constraint)
		const int32 Group1 = 1;
		const int32 Body1 = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, Group1, HeightOffset);
		// Intentionally no AddExternalForceConstraint for Body1

		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, ChaosDeformableTests::DefaultNumFrames, /*NumIterations =*/ 1, ChaosDeformableTests::DefaultFPS);

		// Body0 should have fallen close to analytic free fall
		const FSolverVec3 Body0Disp = Evolution->GetSoftBodyParticlesRange(Body0).GetX(0) - HeightOffset;
		CHECK((Body0Disp - FreeFallDisp).Size() < FreeFallTol);

		// Body1 should NOT have moved (no gravity applied)
		const TArray<FSolverVec3> PostPositions1 = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evolution, Body1);
		INFO("Group 1 particle should not have moved.");
		CHECK_THAT((PostPositions1[0] - HeightOffset).Size(), Catch::Matchers::WithinAbs(0.0, (FSolverReal)UE_KINDA_SMALL_NUMBER));
	}

	// Test: Soft body activation toggle pauses and resumes simulation
	// Setup: Single particle with gravity, deactivate for DefaultNumFrames, reactivate for DefaultNumFrames
	// Verify: Zero displacement while deactivated; reactivated displacement matches FreeFallDisp
	SECTION("SoftBodyActivation")
	{
		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

		const int32 GroupId = 0;
		const int32 SoftBodyId = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, SoftBodyId);

		const TArray<FSolverVec3> InitialPositions = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evolution, SoftBodyId);

		// Deactivate and advance
		Evolution->ActivateSoftBody(SoftBodyId, false);
		CHECK(!Evolution->IsSoftBodyActive(SoftBodyId));
		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, ChaosDeformableTests::DefaultNumFrames);

		// Should not have moved
		const TArray<FSolverVec3> PositionsAfterDeactivated = ChaosDeformableTests::CopySoftBodyParticlePositions(*Evolution, SoftBodyId);
		INFO("Deactivated soft body should not move.");
		CHECK_THAT((PositionsAfterDeactivated[0] - InitialPositions[0]).Size(), Catch::Matchers::WithinAbs(0.0, (FSolverReal)UE_KINDA_SMALL_NUMBER));

		// Reactivate and advance
		Evolution->ActivateSoftBody(SoftBodyId, true);
		CHECK(Evolution->IsSoftBodyActive(SoftBodyId));
		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, ChaosDeformableTests::DefaultNumFrames);

		// Should have fallen close to analytic free fall
		const FSolverVec3 Disp = Evolution->GetSoftBodyParticlesRange(SoftBodyId).GetX(0) - InitialPositions[0];
		CHECK((Disp - FreeFallDisp).Size() < FreeFallTol);
	}

	// Test: Soft body slot recycling after removal
	// Setup: Add 3 particles, remove middle body, add new particle (should recycle the freed slot)
	// Verify: Recycled slot ID matches removed ID; all remaining bodies' displacement matches AnalyticForwardEulerDisplacement
	SECTION("SoftBodyAddRemove")
	{
		TUniquePtr<FDeformableEvolution> Evolution = ChaosDeformableTests::InitDeformableEvolution(PropertyCollection);

		const int32 GroupId = 0;
		const int32 Body0 = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, Body0);
		const int32 Body1 = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, HeightOffset + FSolverVec3(10, 0, 0));
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, Body1);
		const int32 Body2 = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, HeightOffset + FSolverVec3(20, 0, 0));
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, Body2);

		CHECK(Evolution->GetNumSoftBody() == 3);

		// Remove middle body
		Evolution->RemoveSoftBody(Body1);

		// Add a new one (should recycle slot)
		const int32 Body3 = ChaosDeformableTests::InitSingleParticleSoftBody(*Evolution, GroupId, HeightOffset + FSolverVec3(30, 0, 0));
		CHECK(Body1 == Body3); // recycle
		ChaosDeformableTests::AddExternalForceConstraint(*Evolution, PropertyCollection, Body3);

		const FSolverReal InitialZ0 = Evolution->GetSoftBodyParticlesRange(Body0).GetX(0).Z;
		const FSolverReal InitialZ2 = Evolution->GetSoftBodyParticlesRange(Body2).GetX(0).Z;
		const FSolverReal InitialZ3 = Evolution->GetSoftBodyParticlesRange(Body3).GetX(0).Z;

		// Advance
		ChaosDeformableTests::AdvanceTime(*Evolution, PropertyCollection, ChaosDeformableTests::DefaultNumFrames);

		// All remaining bodies should have fallen close to analytic free fall
		const FSolverVec3 Disp0 = Evolution->GetSoftBodyParticlesRange(Body0).GetX(0) - FSolverVec3(HeightOffset.X, HeightOffset.Y, InitialZ0);
		const FSolverVec3 Disp2 = Evolution->GetSoftBodyParticlesRange(Body2).GetX(0) - FSolverVec3(HeightOffset.X + 20, HeightOffset.Y, InitialZ2);
		const FSolverVec3 Disp3 = Evolution->GetSoftBodyParticlesRange(Body3).GetX(0) - FSolverVec3(HeightOffset.X + 30, HeightOffset.Y, InitialZ3);
		CHECK((Disp0 - FreeFallDisp).Size() < FreeFallTol);
		CHECK((Disp2 - FreeFallDisp).Size() < FreeFallTol);
		CHECK((Disp3 - FreeFallDisp).Size() < FreeFallTol);
	}

	// Test: Damping coefficient reduces gravity-induced displacement
	// Setup: Three single particles — undamped (0), light damping (0.1), fully damped (1.0)
	// Verify: Undamped matches FreeFallDisp; light < undamped; fully damped = zero (DampingIntegrated=0)
	SECTION("Damping")
	{
		auto SimulateDampedParticle = [&](float DampingValue) -> FSolverVec3
		{
			TSharedPtr<FManagedArrayCollection> DampCollection = MakeShared<FManagedArrayCollection>(FManagedArrayCollection());
			FCollectionPropertyMutableFacade DampProps(DampCollection);
			DampProps.DefineSchema();
			DampProps.AddWeightedFloatValue(FName(TEXT("DampingCoefficient")), FVector2f(DampingValue, DampingValue));

			TUniquePtr<FDeformableEvolution> Evo = ChaosDeformableTests::InitDeformableEvolution(DampProps);
			const int32 BodyId = ChaosDeformableTests::InitSingleParticleSoftBody(*Evo, 0, HeightOffset);
			ChaosDeformableTests::AddExternalForceConstraint(*Evo, DampProps, BodyId);
			ChaosDeformableTests::AdvanceTime(*Evo, DampProps, ChaosDeformableTests::DefaultNumFrames);
			return Evo->GetSoftBodyParticlesRange(BodyId).GetX(0) - HeightOffset;
		};

		const FSolverVec3 Disp0 = SimulateDampedParticle(0.f);
		const FSolverVec3 Disp01 = SimulateDampedParticle(0.1f);
		const FSolverVec3 Disp1 = SimulateDampedParticle(1.f);

		INFO("Damping=0 disp = " << Disp0.Size() << ", Damping=0.1 disp = " << Disp01.Size() << ", Damping=1 disp = " << Disp1.Size());
		// Undamped matches analytic free fall
		CHECK((Disp0 - FreeFallDisp).Size() < FreeFallTol);
		// Light damping falls less than undamped
		CHECK(Disp01.Size() < Disp0.Size());
		CHECK(Disp01.Size() > 0);
		// Full damping freezes the particle (DampingPowDt=0, DampingIntegrated=0)
		CHECK_THAT(Disp1.Size(), Catch::Matchers::WithinAbs(0.0, (FSolverReal)UE_KINDA_SMALL_NUMBER));
	}

	// Test: PBD iteration count does not affect unconstrained free-fall result
	// Setup: Single particle free-fall for DefaultNumFrames at DefaultFPS, 1 vs 10 PBD iterations
	// Verify: Both displacement vectors match AnalyticForwardEulerDisplacement (iterations only affect constraint solving)
	SECTION("PBDIterationCountInvariance")
	{
		// Single substep
		TSharedPtr<FManagedArrayCollection> Col1 = ChaosDeformableTests::CreateZeroDampingCollection();
		FCollectionPropertyMutableFacade Props1(Col1);

		TUniquePtr<FDeformableEvolution> Evo1 = ChaosDeformableTests::InitDeformableEvolution(Props1);
		const int32 Body1 = ChaosDeformableTests::InitSingleParticleSoftBody(*Evo1, 0, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*Evo1, Props1, Body1);
		ChaosDeformableTests::AdvanceTime(*Evo1, Props1, ChaosDeformableTests::DefaultNumFrames, /*NumIterations =*/ 1, ChaosDeformableTests::DefaultFPS);
		const FSolverVec3 DispSingle = Evo1->GetSoftBodyParticlesRange(Body1).GetX(0) - HeightOffset;

		// Higher PBD iteration count (refines constraint solving, should not affect unconstrained free fall)
		TSharedPtr<FManagedArrayCollection> Col10 = ChaosDeformableTests::CreateZeroDampingCollection();
		FCollectionPropertyMutableFacade Props10(Col10);

		TUniquePtr<FDeformableEvolution> Evo10 = ChaosDeformableTests::InitDeformableEvolution(Props10);
		const int32 Body10 = ChaosDeformableTests::InitSingleParticleSoftBody(*Evo10, 0, HeightOffset);
		ChaosDeformableTests::AddExternalForceConstraint(*Evo10, Props10, Body10);
		ChaosDeformableTests::AdvanceTime(*Evo10, Props10, ChaosDeformableTests::DefaultNumFrames, /*NumIterations =*/ 10, ChaosDeformableTests::DefaultFPS);
		const FSolverVec3 DispMulti = Evo10->GetSoftBodyParticlesRange(Body10).GetX(0) - HeightOffset;

		// Both should match analytic free fall
		CHECK((DispSingle - FreeFallDisp).Size() < FreeFallTol);
		CHECK((DispMulti - FreeFallDisp).Size() < FreeFallTol);
	}
}
