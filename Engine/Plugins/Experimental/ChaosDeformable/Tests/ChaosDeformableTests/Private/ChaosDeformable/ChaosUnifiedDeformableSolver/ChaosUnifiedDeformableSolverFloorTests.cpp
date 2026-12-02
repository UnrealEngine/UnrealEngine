// Copyright Epic Games, Inc. All Rights Reserved.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableFleshTestFixture.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/PBDSoftBodyCollisionConstraint.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationFlesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"

namespace ChaosDeformableTests::Private
{
	constexpr float FloorTestDropHeight = 10.f;
	constexpr int32 FloorTestNumFrames = 30;
	constexpr float FloorTestTolerance = 0.5f;
	// No collision thickness is authored, so the collision constraint uses its default
	constexpr float FloorTestThickness = Chaos::Softs::FPBDSoftBodyCollisionConstraint::DefaultCollisionThickness;

	// The solver keys are protected on FUnifiedDeformableSolver
	void SetFloorTestUseFloor(const TSharedPtr<FManagedArrayCollection>& SolverCollection, bool bUseFloor)
	{
		SetProperty(SolverCollection, FName("UseFloor"), bUseFloor);
	}

	TSharedPtr<FManagedArrayCollection> MakeFloorTestSolverCollection(bool bUseFloor, int32 NumIterations = 1)
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeSolverPropertyCollection(NumIterations);
		SetFloorTestUseFloor(Collection, bUseFloor);
		return Collection;
	}

	TArray<TSharedPtr<const FManagedArrayCollection>> MakeFloorTestSolverCollections(const TSharedPtr<FManagedArrayCollection>& SolverCollection)
	{
		TArray<TSharedPtr<const FManagedArrayCollection>> Collections;
		Collections.Add(SolverCollection);
		return Collections;
	}

	Chaos::FDeformableSimulationCloth* AddFloorTestCloth(FDeformableSolverTestScene& Scene)
	{
		return Scene.AddCloth(MakeGridLOD(3, 3, 10.f, FVector3f(-10.f, -10.f, FloorTestDropHeight)), MakeClothPropertyCollection());
	}

	/** Simulate a falling cloth with or without the floor, return the lowest particle Z. */
	float RunFloorTestCloth(bool bUseFloor)
	{
		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFloorTestSolverCollection(bUseFloor);
		FDeformableSolverTestScene Scene(MakeFloorTestSolverCollections(SolverCollection));
		Chaos::FDeformableSimulationCloth* const Cloth = AddFloorTestCloth(Scene);
		Scene.Simulate(FloorTestNumFrames);
		CHECK(AreAllFinite(Cloth->GetParticlePositions()));
		return GetMinPositionZ(Cloth->GetParticlePositions());
	}
}

// Test: The UseFloor solver property (FUnifiedDeformableSolver::UpdateFloorCollisions)
// Setup: Dynamic 3x3 cloth grid or 2x2x2 tetrahedral flesh cube dropped from 10 cm for 30 frames, with and without UseFloor
// Verify: With the floor the particles rest at world Z = 0 plus the default collision thickness, also with a shifted local space;
// without it, or after turning it off, they fall through
TEST_CASE("UnifiedDeformableSolverFloor", "[ChaosDeformable][Solver][Collision][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	SECTION("FloorStopsFallingCloth")
	{
		const float MinZWithFloor = RunFloorTestCloth(/*bUseFloor =*/ true);
		const float MinZWithoutFloor = RunFloorTestCloth(/*bUseFloor =*/ false);
		INFO("Cloth min Z: with floor " << MinZWithFloor << ", without " << MinZWithoutFloor);
		CHECK_THAT(MinZWithFloor, Catch::Matchers::WithinAbs(FloorTestThickness, FloorTestTolerance));
		CHECK(MinZWithoutFloor < -100.f);
	}

	SECTION("FloorStaysAtWorldZeroWithLocalSpaceOffset")
	{
		constexpr double LocalSpaceZ = 50.;
		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFloorTestSolverCollection(/*bUseFloor =*/ true);
		FDeformableSolverTestScene Scene(MakeFloorTestSolverCollections(SolverCollection));
		Scene.GetSolver().SetLocalSpaceLocation(Chaos::FVec3(0., 0., LocalSpaceZ), /*bReset =*/ true);
		Chaos::FDeformableSimulationCloth* const Cloth = AddFloorTestCloth(Scene);
		const float StartWorldZ = GetAveragePosition(Cloth->GetParticlePositions()).Z + (float)LocalSpaceZ;
		INFO("Start world Z = " << StartWorldZ);
		REQUIRE_THAT(StartWorldZ, Catch::Matchers::WithinAbs(FloorTestDropHeight, 1.e-3f));

		Scene.Simulate(FloorTestNumFrames);
		const float MinWorldZ = GetMinPositionZ(Cloth->GetParticlePositions()) + (float)LocalSpaceZ;
		INFO("Min world Z = " << MinWorldZ);
		CHECK(AreAllFinite(Cloth->GetParticlePositions()));
		CHECK_THAT(MinWorldZ, Catch::Matchers::WithinAbs(FloorTestThickness, FloorTestTolerance));
	}

	SECTION("DisablingFloorReleasesCloth")
	{
		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFloorTestSolverCollection(/*bUseFloor =*/ true);
		FDeformableSolverTestScene Scene(MakeFloorTestSolverCollections(SolverCollection));
		Chaos::FDeformableSimulationCloth* const Cloth = AddFloorTestCloth(Scene);
		Scene.Simulate(FloorTestNumFrames);
		const float LandedMinZ = GetMinPositionZ(Cloth->GetParticlePositions());

		SetFloorTestUseFloor(SolverCollection, false);
		Scene.GetSolverConfig().Initialize(MakeFloorTestSolverCollections(SolverCollection), /*bForceDirty =*/ true);
		Scene.Simulate(10);
		const float ReleasedMinZ = GetMinPositionZ(Cloth->GetParticlePositions());
		INFO("Min Z landed " << LandedMinZ << ", after disabling the floor " << ReleasedMinZ);
		CHECK_THAT(LandedMinZ, Catch::Matchers::WithinAbs(FloorTestThickness, FloorTestTolerance));
		CHECK(ReleasedMinZ < -10.f);
	}

	SECTION("FloorStopsFallingFlesh")
	{
		float MinZ[2] = { 0.f, 0.f };
		for (int32 UseFloor = 0; UseFloor < 2; ++UseFloor)
		{
			const TSharedPtr<FManagedArrayCollection> RestCollection = MakeFleshCubeRestCollection(/*NumCells =*/ 2, /*CellSize =*/ 5.f,
				FVector3f(-5.f, -5.f, FloorTestDropHeight), /*VertexMass =*/ 1.f, /*Stiffness =*/ 1.e5f);
			const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFloorTestSolverCollection(UseFloor != 0, /*NumIterations =*/ 10);
			FFleshCubeTestDeformable Deformable(RestCollection, MakeFleshCubePropertyCollection());
			FDeformableSolverTestScene Scene(MakeFloorTestSolverCollections(SolverCollection));
			Scene.GetSolver().AddDeformable(&Deformable.Flesh);
			Scene.Simulate(FloorTestNumFrames);
			CHECK(AreAllFinite(Deformable.Flesh.GetParticlePositions()));
			MinZ[UseFloor] = GetMinPositionZ(Deformable.Flesh.GetParticlePositions());
		}
		INFO("Flesh min Z: with floor " << MinZ[1] << ", without " << MinZ[0]);
		CHECK_THAT(MinZ[1], Catch::Matchers::WithinAbs(FloorTestThickness, FloorTestTolerance));
		CHECK(MinZ[0] < -100.f);
	}
}
