// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableRecordingDebugDraw.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"
#include "Math/Transform.h"

namespace ChaosDeformableTests::Private
{
	constexpr float BaseTestSpacing = 10.f;

	TArray<Chaos::Softs::FSolverVec3> MakeBaseTestSolverPositions(TConstArrayView<FVector3f> Positions, const FVector3f& Offset = FVector3f::ZeroVector)
	{
		TArray<Chaos::Softs::FSolverVec3> Result;
		Result.Reserve(Positions.Num());
		for (const FVector3f& Position : Positions)
		{
			Result.Emplace(Position + Offset);
		}
		return Result;
	}

	TArray<FFakeMeshLOD> MakeBaseTestGridLODs(int32 NumLODs, int32 NumX = 3, int32 NumY = 3)
	{
		TArray<FFakeMeshLOD> LODs;
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			LODs.Add(MakeGridLOD(NumX, NumY, BaseTestSpacing));
		}
		return LODs;
	}

	TSharedPtr<FManagedArrayCollection> MakeBaseTestKinematicCollection()
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetWeightedProperty(Collection, Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f));
		return Collection;
	}

	void AddBaseTestKinematicSet(FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection, const FString& SetName, const TArray<int32>& Vertices)
	{
		TSet<int32>& Set = LOD.VertexSets.Add(SetName);
		for (const int32 Vertex : Vertices)
		{
			Set.Add(Vertex);
		}
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		Properties.AddStringValue(Chaos::FDeformableSimulationCloth::KinematicVertices3DName, SetName);
	}

	TArray<Chaos::Softs::FSolverVec3> GetBaseTestRestPositions(FDeformableSolverTestScene& Scene, const Chaos::FDeformableSimulationCloth* Cloth, int32 LODIndex = 0)
	{
		return MakeBaseTestSolverPositions(Scene.GetMesh(Cloth).GetLOD(LODIndex).Positions);
	}

	// One symplectic Euler step from rest moves by g * dt^2, so N frames after a reset fall N * (N + 1) / 2 times that
	float GetBaseTestFallAfterReset(int32 NumFrames)
	{
		return FMath::Abs(SolverTestDefaultGravityZ) * SolverTestDeltaTime * SolverTestDeltaTime * (float)(NumFrames * (NumFrames + 1)) * 0.5f;
	}

#if CHAOS_DEBUG_DRAW
	/** The TeleportReset draw is the wire mesh of the current particle positions, colored by the request the solver just consumed. */
	void CheckBaseTestTeleportResetDraw(FDeformableSolverTestScene& Scene, const Chaos::FDeformableSimulationCloth& Cloth, const FLinearColor& ExpectedColor)
	{
		const TConstArrayView<uint32> Indices = Scene.GetMesh(&Cloth).GetLOD(0).Indices;
		const TConstArrayView<Chaos::Softs::FSolverVec3> Positions = Cloth.GetParticlePositions();
		const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::TeleportReset);
		CHECK(Draw.GetLines().Num() == Indices.Num());
		for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
		{
			const int32 Start = FindDrawnPosition(Positions, Params, Line.Start, DebugDrawTolerance);
			const int32 End = FindDrawnPosition(Positions, Params, Line.End, DebugDrawTolerance);
			INFO("Drawn edge from particle " << Start << " to particle " << End);
			REQUIRE(Start != INDEX_NONE);
			REQUIRE(End != INDEX_NONE);
			bool bIsTriangleEdge = false;
			for (int32 Index = 0; Index + 2 < Indices.Num(); Index += 3)
			{
				for (int32 Edge = 0; Edge < 3; ++Edge)
				{
					const int32 A = (int32)Indices[Index + Edge];
					const int32 B = (int32)Indices[Index + (Edge + 1) % 3];
					bIsTriangleEdge |= (A == Start && B == End) || (A == End && B == Start);
				}
			}
			CHECK(bIsTriangleEdge);
			CHECK(Line.Color.Equals(ExpectedColor));
		}
	}
#endif
}

// Test: FDeformableSimulationBase solver membership through FUnifiedDeformableSolver add/remove/refresh/set
// Setup: Grid cloths over fake meshes, added to a test scene solver
// Verify: Duplicate and unknown operations are ignored; removal clears the solver data; refresh and set keep consistent ranges
TEST_CASE("DeformableSimulationBaseSolverMembership", "[ChaosDeformable][Deformable][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	FDeformableSolverTestScene Scene;
	Chaos::Softs::FUnifiedDeformableSolver& Solver = Scene.GetSolver();

	SECTION("AddSetsSolverAndLOD")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeClothPropertyCollection());
		CHECK(Cloth->GetSolver() == &Solver);
		CHECK(Cloth->GetLODIndex() == 0);
		CHECK(GetCurrentNumParticles(*Cloth) == 9);
		CHECK(GetCurrentParticleRangeId(*Cloth) != INDEX_NONE);
		CHECK(Cloth->GetParticlePositions().Num() == 9);
		REQUIRE(Solver.GetDeformables().Num() == 1);
		CHECK(Solver.GetDeformables()[0] == Cloth);
		CHECK(Scene.GetEvolution().IsSoftBodyActive(GetCurrentParticleRangeId(*Cloth)));
	}

	SECTION("AddTwiceIsIgnored")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeClothPropertyCollection());
		const int32 ParticleRangeId = GetCurrentParticleRangeId(*Cloth);
		const int32 NumSoftBodies = Scene.GetEvolution().GetNumSoftBody();

		Solver.AddDeformable(Cloth);
		CHECK(Solver.GetDeformables().Num() == 1);
		CHECK(GetCurrentParticleRangeId(*Cloth) == ParticleRangeId);
		CHECK(Scene.GetEvolution().GetNumSoftBody() == NumSoftBodies);
	}

	SECTION("RemoveUnknownIsIgnored")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeClothPropertyCollection());
		Chaos::FDeformableSimulationCloth* const Unknown = Scene.AddCloth(MakeBaseTestGridLODs(1), { MakeClothPropertyCollection() }, /*GroupId =*/ 0, /*bAddToSolver =*/ false);
		const int32 ParticleRangeId = GetCurrentParticleRangeId(*Cloth);

		Solver.RemoveDeformable(Unknown);
		CHECK(Solver.GetDeformables().Num() == 1);
		CHECK(Cloth->GetSolver() == &Solver);
		CHECK(GetCurrentParticleRangeId(*Cloth) == ParticleRangeId);
		CHECK(Unknown->GetSolver() == nullptr);
	}

	SECTION("RemoveClearsSolverAndLOD")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeBaseTestGridLODs(2), { MakeClothPropertyCollection(), MakeClothPropertyCollection() });
		Solver.RemoveDeformable(Cloth);

		CHECK(Cloth->GetSolver() == nullptr);
		CHECK(Cloth->GetLODIndex() == INDEX_NONE);
		CHECK(GetCurrentParticleRangeId(*Cloth) == INDEX_NONE);
		CHECK(GetCurrentNumParticles(*Cloth) == 0);
		CHECK(Cloth->GetParticlePositions().IsEmpty());
		CHECK(Solver.GetDeformables().IsEmpty());
		const TArray<int32> ParticleRangeIds = Cloth->GetParticleRangeIds();
		REQUIRE(ParticleRangeIds.Num() == 2);
		CHECK(ParticleRangeIds[0] == INDEX_NONE);
		CHECK(ParticleRangeIds[1] == INDEX_NONE);
	}

	SECTION("RemoveThenAddAgain")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeClothPropertyCollection());
		Solver.RemoveDeformable(Cloth);
		Solver.AddDeformable(Cloth);

		CHECK(Cloth->GetSolver() == &Solver);
		CHECK(Cloth->GetLODIndex() == 0);
		CHECK(GetCurrentNumParticles(*Cloth) == 9);
		CHECK(GetMaxDistanceBetween(Cloth->GetParticlePositions(), GetBaseTestRestPositions(Scene, Cloth)) < 1.e-4f);
	}

	SECTION("RefreshKeepsParticleCounts")
	{
		Chaos::FDeformableSimulationCloth* const ClothA = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeClothPropertyCollection());
		Chaos::FDeformableSimulationCloth* const ClothB = Scene.AddCloth(MakeGridLOD(2, 4, BaseTestSpacing), MakeClothPropertyCollection());
		Scene.Simulate(3);

		Solver.RefreshDeformables();
		CHECK(GetCurrentNumParticles(*ClothA) == 9);
		CHECK(GetCurrentNumParticles(*ClothB) == 8);
		CHECK(GetCurrentParticleRangeId(*ClothA) != INDEX_NONE);
		CHECK(GetCurrentParticleRangeId(*ClothB) != INDEX_NONE);
		CHECK(GetCurrentParticleRangeId(*ClothA) != GetCurrentParticleRangeId(*ClothB));
		CHECK(Solver.GetDeformables().Num() == 2);
		// Refresh re-adds from scratch, so the particles are back on the animation pose
		CHECK(GetMaxDistanceBetween(ClothA->GetParticlePositions(), GetBaseTestRestPositions(Scene, ClothA)) < 1.e-4f);
	}

	SECTION("RefreshSingleDeformable")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeClothPropertyCollection());
		Chaos::FDeformableSimulationCloth* const Unknown = Scene.AddCloth(MakeBaseTestGridLODs(1), { MakeClothPropertyCollection() }, /*GroupId =*/ 0, /*bAddToSolver =*/ false);

		Solver.RefreshDeformable(Unknown);
		CHECK(Unknown->GetSolver() == nullptr);
		CHECK(GetCurrentNumParticles(*Cloth) == 9);

		Solver.RefreshDeformable(Cloth);
		CHECK(Cloth->GetSolver() == &Solver);
		CHECK(GetCurrentNumParticles(*Cloth) == 9);
		CHECK(GetCurrentParticleRangeId(*Cloth) != INDEX_NONE);
	}

	SECTION("GetDeformableBySoftBodyId")
	{
		Chaos::FDeformableSimulationCloth* const ClothA = Scene.AddCloth(MakeBaseTestGridLODs(2), { MakeClothPropertyCollection(), MakeClothPropertyCollection() });
		Chaos::FDeformableSimulationCloth* const ClothB = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeClothPropertyCollection());

		CHECK(Solver.GetDeformable(GetCurrentParticleRangeId(*ClothA)) == ClothA);
		CHECK(Solver.GetDeformable(GetCurrentParticleRangeId(*ClothB)) == ClothB);
		CHECK(Solver.GetDeformable(9999) == nullptr);
		// Only the current LOD range identifies the deformable
		const TArray<int32> ParticleRangeIdsA = ClothA->GetParticleRangeIds();
		REQUIRE(ParticleRangeIdsA.Num() == 2);
		CHECK(Solver.GetDeformable(ParticleRangeIdsA[1]) == nullptr);
	}

	SECTION("SetDeformablesReplaces")
	{
		Chaos::FDeformableSimulationCloth* const ClothA = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeClothPropertyCollection());
		Chaos::FDeformableSimulationCloth* const ClothB = Scene.AddCloth(MakeBaseTestGridLODs(1, 2, 2), { MakeClothPropertyCollection() }, /*GroupId =*/ 0, /*bAddToSolver =*/ false);

		TArray<Chaos::FDeformableSimulationBase*> NewDeformables = { ClothB };
		Solver.SetDeformables(MoveTemp(NewDeformables));

		CHECK(ClothA->GetSolver() == nullptr);
		CHECK(ClothA->GetLODIndex() == INDEX_NONE);
		CHECK(ClothB->GetSolver() == &Solver);
		CHECK(ClothB->GetLODIndex() == 0);
		CHECK(GetCurrentNumParticles(*ClothB) == 4);
		REQUIRE(Solver.GetDeformables().Num() == 1);
		CHECK(Solver.GetDeformables()[0] == ClothB);
	}

	SECTION("UnaddedDeformableQueries")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeBaseTestGridLODs(3), { MakeClothPropertyCollection(), MakeClothPropertyCollection(), MakeClothPropertyCollection() }, /*GroupId =*/ 0, /*bAddToSolver =*/ false);
		CHECK(Cloth->GetSolver() == nullptr);
		CHECK(Cloth->GetLODIndex() == INDEX_NONE);
		CHECK(GetCurrentNumParticles(*Cloth) == 0);
		CHECK(Cloth->GetLODNumParticles(2) == 9);
		CHECK(Cloth->GetLODNumParticles(3) == 0);
		CHECK(Cloth->GetNumLODData() == 3);
		CHECK(Cloth->GetParticleRangeIds().Num() == 3);
		CHECK(Cloth->GetParticlePositions().IsEmpty());
		CHECK(Cloth->GetTriangleMesh(0) != nullptr);
		CHECK(Cloth->GetTriangleMesh(3) == nullptr);
	}
}

// Test: FDeformableSimulationBase reset and teleport requests
// Setup: Dynamic 3x3 grid cloth falling under default gravity, requests consumed by a zero delta time update so no step runs
// Verify: Reset restores the start pose with zero velocity; teleport carries the particles rigidly; requests latch across invalid LOD frames
TEST_CASE("DeformableSimulationBaseRequests", "[ChaosDeformable][Deformable][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	FDeformableSolverTestScene Scene;
	Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeClothPropertyCollection());
	FFakeSimulationMesh& Mesh = Scene.GetMesh(Cloth);
	const TArray<FSolverVec3> RestPositions = GetBaseTestRestPositions(Scene, Cloth);

	SECTION("ResetRestoresStartPose")
	{
		Scene.Simulate(5);
		REQUIRE(GetMaxDistanceBetween(Cloth->GetParticlePositions(), RestPositions) > 5.f);

		Cloth->RequestReset();
		Scene.Update(0.f);
		CHECK(GetMaxDistanceBetween(Cloth->GetParticlePositions(), RestPositions) < 1.e-4f);
		for (const FSolverVec3& Velocity : Cloth->GetParticleVelocities())
		{
			CHECK(Velocity.Size() < 1.e-4f);
		}
#if CHAOS_DEBUG_DRAW
		CHECK(Cloth->GetTimeSinceLastReset() == 0.f);
		// Red: a reset this frame
		CheckBaseTestTeleportResetDraw(Scene, *Cloth, FLinearColor(1.f, 0.f, 0.f, 1.f));
#endif
	}

	SECTION("ResetIsConsumedOnce")
	{
		Scene.Simulate(5);
		Cloth->RequestReset();
		Scene.Update(0.f);

		constexpr int32 NumFrames = 3;
		Scene.Simulate(NumFrames);
		const float Fall = GetMaxDistanceBetween(Cloth->GetParticlePositions(), RestPositions);
		INFO("Fall after reset = " << Fall << ", expected = " << GetBaseTestFallAfterReset(NumFrames));
		// A request stuck on would reset every frame and never fall further than a single step
		CHECK_THAT(Fall, Catch::Matchers::WithinRel(GetBaseTestFallAfterReset(NumFrames), 1.e-2f));
	}

	SECTION("TeleportCarriesParticles")
	{
		Scene.Simulate(3);
		const TArray<FSolverVec3> Positions = CopyPositions(Cloth->GetParticlePositions());
		const TArray<FSolverVec3> Velocities = CopyPositions(Cloth->GetParticleVelocities());

		const FTransform Jump(FVector(1000., 0., 0.));
		Mesh.SetReferenceBoneTransform(Jump);
		Mesh.SetComponentToWorldTransform(Jump);
		Cloth->RequestTeleport();
		Scene.Update(0.f);

		const TConstArrayView<FSolverVec3> NewPositions = Cloth->GetParticlePositions();
		const TConstArrayView<FSolverVec3> NewVelocities = Cloth->GetParticleVelocities();
		REQUIRE(NewPositions.Num() == Positions.Num());
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			const FSolverVec3 Delta = NewPositions[Index] - Positions[Index];
			INFO("Particle " << Index << " delta = (" << Delta.X << ", " << Delta.Y << ", " << Delta.Z << ")");
			CHECK((Delta - FSolverVec3(1000.f, 0.f, 0.f)).Size() < 1.e-2f);
			CHECK((NewVelocities[Index] - Velocities[Index]).Size() < 1.e-3f);
		}
#if CHAOS_DEBUG_DRAW
		// Green: a teleport this frame; drawn on the carried positions, 1000 cm away from the pre-teleport ones
		CheckBaseTestTeleportResetDraw(Scene, *Cloth, FLinearColor(0.f, 1.f, 0.f, 1.f));
#endif
	}

	SECTION("NoTeleportKeepsWorldPositions")
	{
		// The fixture's unit velocity scales transfer the whole reference motion, so the particles stay put in world space
		Scene.Simulate(3);
		const TArray<FSolverVec3> Positions = CopyPositions(Cloth->GetParticlePositions());

		const FTransform Jump(FVector(1000., 0., 0.));
		Mesh.SetReferenceBoneTransform(Jump);
		Mesh.SetComponentToWorldTransform(Jump);
		Scene.Update(0.f);

		CHECK(GetMaxDistanceBetween(Cloth->GetParticlePositions(), Positions) < 1.e-2f);
	}

	SECTION("ResetLatchesAcrossInvalidLOD")
	{
		Scene.Simulate(5);
		Cloth->RequestReset();

		Mesh.SetLODIndex(INDEX_NONE);
		Scene.Update(0.f);
		CHECK(Cloth->GetLODIndex() == INDEX_NONE);
		CHECK(Cloth->GetParticlePositions().IsEmpty());
		CHECK(Cloth->GetNumActiveKinematicParticles() == 0);
		CHECK(Cloth->GetNumActiveDynamicParticles() == 0);
		CHECK_FALSE(Scene.GetEvolution().IsSoftBodyActive(Cloth->GetParticleRangeIds()[0]));

		// Second invalid frame takes the early out
		Scene.Update(0.f);
		CHECK(Cloth->GetLODIndex() == INDEX_NONE);

		Mesh.SetLODIndex(0);
		Scene.Update(0.f);
		CHECK(Cloth->GetLODIndex() == 0);
		CHECK(Scene.GetEvolution().IsSoftBodyActive(GetCurrentParticleRangeId(*Cloth)));
		CHECK(GetMaxDistanceBetween(Cloth->GetParticlePositions(), RestPositions) < 1.e-4f);

		constexpr int32 NumFrames = 3;
		Scene.Simulate(NumFrames);
		CHECK_THAT(GetMaxDistanceBetween(Cloth->GetParticlePositions(), RestPositions), Catch::Matchers::WithinRel(GetBaseTestFallAfterReset(NumFrames), 1.e-2f));
	}

	SECTION("TeleportAcrossInvalidLODResets")
	{
		// Coming back from no LOD there is nothing to carry over, so the cloth restarts from the animation pose
		Scene.Simulate(5);
		Cloth->RequestTeleport();
		Mesh.SetLODIndex(INDEX_NONE);
		Scene.Update(0.f);
		Mesh.SetLODIndex(0);
		Scene.Update(0.f);
		CHECK(GetMaxDistanceBetween(Cloth->GetParticlePositions(), RestPositions) < 1.e-4f);
	}

	SECTION("NoLODIsNotADeformableId")
	{
		Mesh.SetLODIndex(INDEX_NONE);
		Scene.Update(0.f);
		REQUIRE(GetCurrentParticleRangeId(*Cloth) == INDEX_NONE);
		// Candidate bug: GetDeformable matches INDEX_NONE against a deformable with no current LOD
		CHECK(Scene.GetSolver().GetDeformable(INDEX_NONE) == nullptr);
	}
}

// Test: FDeformableSimulationBase queries that depend on the solver state
// Setup: 3x3 grid cloths, kinematic or dynamic, optionally simulated in a translated and scaled solver local space
// Verify: Bounds are returned in world space; gravity, particle stats and property strings reflect the config and solver
TEST_CASE("DeformableSimulationBaseQueries", "[ChaosDeformable][Deformable][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	FDeformableSolverTestScene Scene;
	Chaos::Softs::FUnifiedDeformableSolver& Solver = Scene.GetSolver();

	SECTION("BoundsIncludeLocalSpace")
	{
		Solver.SetLocalSpaceLocation(Chaos::FVec3(100., 50., 0.), /*bReset =*/ true);
		Solver.SetLocalSpaceScale(2., /*bReset =*/ true);
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeBaseTestKinematicCollection());
		Scene.Simulate(1);

		// Solver space is (world - location) / scale
		const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
		REQUIRE(Positions.Num() == 9);
		INFO("Particle 0 = (" << Positions[0].X << ", " << Positions[0].Y << ", " << Positions[0].Z << ")");
		CHECK((Positions[0] - FSolverVec3(-50.f, -25.f, 0.f)).Size() < 1.e-3f);
		CHECK((Positions[8] - FSolverVec3(-40.f, -15.f, 0.f)).Size() < 1.e-3f);

		const Chaos::FAABB3 Box = Cloth->CalculateBoundingBox();
		CHECK((Box.Min() - Chaos::FVec3(0.)).Size() < 1.e-2);
		CHECK((Box.Max() - Chaos::FVec3(20., 20., 0.)).Size() < 1.e-2);

		const FBoxSphereBounds Bounds = Solver.CalculateBounds();
		CHECK((Bounds.Origin - FVector(10., 10., 0.)).Size() < 1.e-2);
		CHECK((Bounds.BoxExtent - FVector(10., 10., 0.)).Size() < 1.e-2);
	}

	SECTION("BoundsFollowKinematicParticles")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeBaseTestKinematicCollection());
		Scene.GetMesh(Cloth).SetComponentToWorldTransform(FTransform(FVector(0., 0., 50.)));
		Scene.Simulate(1);
		const FBoxSphereBounds Bounds = Solver.CalculateBounds();
		CHECK_THAT(Bounds.Origin.Z, Catch::Matchers::WithinAbs(50., 1.e-2));
	}

	SECTION("BoundsUnionAcrossDeformables")
	{
		Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeBaseTestKinematicCollection());
		Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing, FVector3f(100.f, 0.f, 0.f)), MakeBaseTestKinematicCollection());
		Scene.Update(0.f);
		const FBoxSphereBounds Bounds = Solver.CalculateBounds();
		CHECK((Bounds.Origin - FVector(60., 10., 0.)).Size() < 1.e-2);
		CHECK((Bounds.BoxExtent - FVector(60., 10., 0.)).Size() < 1.e-2);
	}

	SECTION("GravityReportsSolverGravity")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeClothPropertyCollection());
		Scene.Simulate(1);
		CHECK_THAT(Cloth->GetGravity().Z, Catch::Matchers::WithinRel(SolverTestDefaultGravityZ, 1.e-5f));

		Solver.SetGravity(FSolverVec3(0.f, 0.f, -100.f));
		Scene.Simulate(1);
		CHECK_THAT(Cloth->GetGravity().Z, Catch::Matchers::WithinRel(-100.f, 1.e-5f));
	}

	SECTION("AllKinematicStats")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, BaseTestSpacing), MakeBaseTestKinematicCollection());
		CHECK(Cloth->GetNumActiveKinematicParticles() == 9);
		CHECK(Cloth->GetNumActiveDynamicParticles() == 0);
	}

	SECTION("KinematicSetStats")
	{
		FFakeMeshLOD LOD = MakeGridLOD(3, 3, BaseTestSpacing);
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		AddBaseTestKinematicSet(LOD, Collection, TEXT("Pinned"), { 0, 1, 2 });
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		CHECK(Cloth->GetNumActiveKinematicParticles() == 3);
		CHECK(Cloth->GetNumActiveDynamicParticles() == 6);
		CHECK(Cloth->GetPropertyString(Chaos::FDeformableSimulationCloth::KinematicVertices3DName) == TEXT("Pinned"));
		const TSet<int32>* const PinnedSet = Cloth->GetVertexSetByName(TEXT("Pinned"));
		REQUIRE(PinnedSet != nullptr);
		CHECK(PinnedSet->Num() == 3);
		CHECK(Cloth->GetAllVertexSetNames().Contains(TEXT("Pinned")));
	}
}
