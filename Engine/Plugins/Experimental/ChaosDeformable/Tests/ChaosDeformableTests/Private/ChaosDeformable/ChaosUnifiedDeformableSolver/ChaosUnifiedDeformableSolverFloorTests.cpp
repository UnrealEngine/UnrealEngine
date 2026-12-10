// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableFleshTestFixture.h"
#include "Common/ChaosDeformableRecordingDebugDraw.h"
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

#if CHAOS_DEBUG_DRAW
namespace ChaosDeformableTests::Private
{
	constexpr double FloorDrawTestGapTolerance = 0.05;
	constexpr double FloorDrawTestShapeTolerance = 1.e-3;
	constexpr double FloorDrawTestLocalSpaceZ = 50.;

	/** Plane through the lines of a collision draw that only shows the floor; false when no two lines span a plane. */
	bool GetDrawnPlane(const FRecordingDebugDraw& Draw, FVector& OutPoint, FVector& OutNormal)
	{
		const TArray<FRecordingDebugDraw::FLine>& Lines = Draw.GetLines();
		if (Lines.IsEmpty())
		{
			return false;
		}
		const FVector Direction = Lines[0].End - Lines[0].Start;
		for (const FRecordingDebugDraw::FLine& Line : Lines)
		{
			const FVector Normal = FVector::CrossProduct(Direction, Line.End - Line.Start);
			if (Normal.SizeSquared() > UE_DOUBLE_KINDA_SMALL_NUMBER)
			{
				OutPoint = Lines[0].Start;
				OutNormal = Normal.GetUnsafeNormal();
				return true;
			}
		}
		return false;
	}

	/** Both collision draw modes show one plane, and every given particle rests on it inflated by the collision thickness. */
	void CheckRestingOnDrawnFloor(FDeformableSolverTestScene& Scene, TConstArrayView<Chaos::Softs::FSolverVec3> Positions)
	{
		const FVector LocalSpaceLocation(Scene.GetSolver().GetLocalSpaceLocation());
		const double LocalSpaceScale = Scene.GetSolver().GetLocalSpaceScale();
		for (const EDeformableDebugDraw Mode : { EDeformableDebugDraw::Collision, EDeformableDebugDraw::CollisionWireframe })
		{
			INFO("Debug draw mode " << (int32)Mode);
			const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, Mode);
			FVector PlanePoint;
			FVector PlaneNormal;
			REQUIRE(GetDrawnPlane(Draw, PlanePoint, PlaneNormal));
			for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
			{
				CHECK(FMath::Abs(FVector::DotProduct(Line.Start - PlanePoint, PlaneNormal)) < FloorDrawTestShapeTolerance);
				CHECK(FMath::Abs(FVector::DotProduct(Line.End - PlanePoint, PlaneNormal)) < FloorDrawTestShapeTolerance);
			}
			for (int32 Index = 0; Index < Positions.Num(); ++Index)
			{
				const FVector Position = LocalSpaceLocation + LocalSpaceScale * FVector(Positions[Index]);
				const double DistanceToDrawnPlane = FMath::Abs(FVector::DotProduct(Position - PlanePoint, PlaneNormal));
				INFO("Particle " << Index << " distance to the drawn floor = " << DistanceToDrawnPlane);
				CHECK_THAT(DistanceToDrawnPlane, Catch::Matchers::WithinAbs(FloorTestThickness, FloorDrawTestGapTolerance));
			}
		}
	}

	bool IsCollisionDrawEmpty(FDeformableSolverTestScene& Scene)
	{
		return RecordDebugDraw(Scene, EDeformableDebugDraw::Collision).GetLines().IsEmpty()
			&& RecordDebugDraw(Scene, EDeformableDebugDraw::CollisionWireframe).GetLines().IsEmpty();
	}
}

// Test: Collision and CollisionWireframe debug draws of the UseFloor floor, the only collider in the scene
// Setup: The UnifiedDeformableSolverFloor scenes: 3x3 cloth grid (also with a shifted local space) or 2x2x2 flesh cube dropped from 10 cm for 30 frames; then UseFloor turned off for 10 frames
// Verify: Resting cloth particles and the flesh bottom face lie on the drawn floor plane inflated by the collision thickness;
// without UseFloor, or once it is turned off, the cloth falls through and no floor is drawn
TEST_CASE("UnifiedDeformableSolverFloorDebugDraw", "[ChaosDeformable][Solver][Collision][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	SECTION("ClothRestsOnDrawnFloor")
	{
		for (const double LocalSpaceZ : { 0., FloorDrawTestLocalSpaceZ })
		{
			INFO("Local space Z = " << LocalSpaceZ);
			const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFloorTestSolverCollection(/*bUseFloor =*/ true);
			FDeformableSolverTestScene Scene(MakeFloorTestSolverCollections(SolverCollection));
			Scene.GetSolver().SetLocalSpaceLocation(Chaos::FVec3(0., 0., LocalSpaceZ), /*bReset =*/ true);
			Chaos::FDeformableSimulationCloth* const Cloth = AddFloorTestCloth(Scene);
			Scene.Simulate(FloorTestNumFrames);
			CheckRestingOnDrawnFloor(Scene, Cloth->GetParticlePositions());
		}
	}

	SECTION("FloorNotDrawnWithoutUseFloor")
	{
		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFloorTestSolverCollection(/*bUseFloor =*/ false);
		FDeformableSolverTestScene Scene(MakeFloorTestSolverCollections(SolverCollection));
		Chaos::FDeformableSimulationCloth* const Cloth = AddFloorTestCloth(Scene);
		Scene.Simulate(FloorTestNumFrames);
		CHECK(GetMinPositionZ(Cloth->GetParticlePositions()) < -100.f);
		CHECK(IsCollisionDrawEmpty(Scene));
	}

	SECTION("DisabledFloorNotDrawn")
	{
		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFloorTestSolverCollection(/*bUseFloor =*/ true);
		FDeformableSolverTestScene Scene(MakeFloorTestSolverCollections(SolverCollection));
		Chaos::FDeformableSimulationCloth* const Cloth = AddFloorTestCloth(Scene);
		Scene.Simulate(FloorTestNumFrames);
		CHECK_FALSE(IsCollisionDrawEmpty(Scene));

		SetFloorTestUseFloor(SolverCollection, false);
		Scene.GetSolverConfig().Initialize(MakeFloorTestSolverCollections(SolverCollection), /*bForceDirty =*/ true);
		Scene.Simulate(10);
		CHECK(GetMinPositionZ(Cloth->GetParticlePositions()) < -10.f);
		CHECK(IsCollisionDrawEmpty(Scene));
	}

	SECTION("FleshRestsOnDrawnFloor")
	{
		constexpr float CellSize = 5.f;
		const TSharedPtr<FManagedArrayCollection> RestCollection = MakeFleshCubeRestCollection(/*NumCells =*/ 2, CellSize,
			FVector3f(-5.f, -5.f, FloorTestDropHeight), /*VertexMass =*/ 1.f, /*Stiffness =*/ 1.e5f);
		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFloorTestSolverCollection(/*bUseFloor =*/ true, /*NumIterations =*/ 10);
		FFleshCubeTestDeformable Deformable(RestCollection, MakeFleshCubePropertyCollection());
		FDeformableSolverTestScene Scene(MakeFloorTestSolverCollections(SolverCollection));
		Scene.GetSolver().AddDeformable(&Deformable.Flesh);
		Scene.Simulate(FloorTestNumFrames);

		const TConstArrayView<Chaos::Softs::FSolverVec3> Positions = Deformable.Flesh.GetParticlePositions();
		const float MinZ = GetMinPositionZ(Positions);
		TArray<Chaos::Softs::FSolverVec3> BottomFacePositions;
		for (const Chaos::Softs::FSolverVec3& Position : Positions)
		{
			if (Position.Z < MinZ + 0.5f * CellSize)
			{
				BottomFacePositions.Add(Position);
			}
		}
		CHECK(BottomFacePositions.Num() == 9);
		CheckRestingOnDrawnFloor(Scene, BottomFacePositions);
	}
}
#endif // CHAOS_DEBUG_DRAW
