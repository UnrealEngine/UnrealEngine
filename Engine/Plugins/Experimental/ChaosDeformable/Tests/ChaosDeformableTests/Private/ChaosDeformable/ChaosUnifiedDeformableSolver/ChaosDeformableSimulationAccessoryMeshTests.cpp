// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableFakeSimulationMesh.h"
#include "ChaosCloth/ChaosClothingSimulationDefaultAccessoryMesh.h"
#include "ChaosCloth/ChaosClothingSimulationMesh.h"

namespace ChaosDeformableTests::Private
{
	constexpr int32 AccessoryTestMorphVertex = 4;

	/** Two LOD fake mesh; LOD 1 is offset in Z and carries a morph target raising the center vertex by 2 cm. */
	FFakeSimulationMesh MakeAccessoryTestMesh()
	{
		TArray<FFakeMeshLOD> LODs;
		LODs.Add(MakeGridLOD(3, 3, 10.f));
		FFakeMeshLOD& LOD1 = LODs.Add_GetRef(MakeGridLOD(3, 3, 10.f, FVector3f(0.f, 0.f, 5.f)));
		LOD1.AddMorphTarget(TEXT("Raise"), { AccessoryTestMorphVertex }, { FVector3f(0.f, 0.f, 2.f) });
		return FFakeSimulationMesh(MoveTemp(LODs));
	}

	void MakeAccessoryTestInputs(const FFakeSimulationMesh& Mesh, int32 LODIndex, TArray<Chaos::Softs::FSolverVec3>& OutPositions, TArray<Chaos::Softs::FSolverVec3>& OutNormals)
	{
		OutPositions.Reset();
		OutNormals.Reset();
		for (const FVector3f& Position : Mesh.GetPositions(LODIndex))
		{
			OutPositions.Emplace(Position);
		}
		for (const FVector3f& Normal : Mesh.GetNormals(LODIndex))
		{
			OutNormals.Emplace(Normal);
		}
	}

	bool AreAccessoryTestArraysEqual(TConstArrayView<Chaos::Softs::FSolverVec3> A, TConstArrayView<Chaos::Softs::FSolverVec3> B)
	{
		if (A.Num() != B.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < A.Num(); ++Index)
		{
			if (A[Index] != B[Index])
			{
				return false;
			}
		}
		return true;
	}
}

// Test: FClothingSimulationDefaultAccessoryMesh, the default accessory mesh used by the deformable cloth for skinning
// Setup: Two LOD fake mesh with distinct positions per LOD and a morph target on LOD 1
// Verify: Every query forwards to the mesh for the LOD fixed at construction; invalid LODs return empty data
TEST_CASE("DeformableDefaultAccessoryMesh", "[ChaosDeformable][AccessoryMesh][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const FFakeSimulationMesh Mesh = MakeAccessoryTestMesh();

	SECTION("ForwardsFixedLOD")
	{
		const Chaos::FClothingSimulationDefaultAccessoryMesh AccessoryMesh = Mesh.GetDefaultAccessoryMesh(1);
		CHECK(static_cast<const void*>(&AccessoryMesh.GetMesh()) == static_cast<const void*>(&Mesh));
		CHECK(AccessoryMesh.GetLODIndex() == 1);
		CHECK(AccessoryMesh.GetAccessoryMeshName() == FName("DefaultAccessoryMesh"));
		CHECK(AccessoryMesh.GetNumPoints() == Mesh.GetNumPoints(1));
		CHECK(AccessoryMesh.GetNumPatternPoints() == Mesh.GetNumPatternPoints(1));
		CHECK(AccessoryMesh.GetPositions().GetData() == Mesh.GetPositions(1).GetData());
		CHECK(AccessoryMesh.GetNormals().GetData() == Mesh.GetNormals(1).GetData());
		CHECK(AccessoryMesh.GetPositions()[0].Z == 5.f);
		CHECK(AccessoryMesh.GetBoneData().Num() == Mesh.GetBoneData(1).Num());
	}

	SECTION("ForwardsMorphTargets")
	{
		const Chaos::FClothingSimulationDefaultAccessoryMesh AccessoryMesh(Mesh, 1);
		REQUIRE(AccessoryMesh.GetAllMorphTargetNames().Num() == 1);
		CHECK(AccessoryMesh.GetAllMorphTargetNames()[0] == TEXT("Raise"));
		const int32 MorphTargetIndex = AccessoryMesh.FindMorphTargetByName(TEXT("Raise"));
		CHECK(MorphTargetIndex == 0);
		CHECK(AccessoryMesh.FindMorphTargetByName(TEXT("Missing")) == INDEX_NONE);
		CHECK(AccessoryMesh.GetMorphTargetIndices(MorphTargetIndex).Num() == 1);
		CHECK(AccessoryMesh.GetMorphTargetPositionDeltas(MorphTargetIndex).Num() == 1);
		CHECK(AccessoryMesh.GetMorphTargetTangentZDeltas(MorphTargetIndex).Num() == 1);
		CHECK(AccessoryMesh.GetMorphTargetPositionDeltas(1).IsEmpty());
	}

	SECTION("OtherLODHasNoMorphTargets")
	{
		const Chaos::FClothingSimulationDefaultAccessoryMesh AccessoryMesh = Mesh.GetDefaultAccessoryMesh(0);
		CHECK(AccessoryMesh.GetAllMorphTargetNames().IsEmpty());
		CHECK(AccessoryMesh.FindMorphTargetByName(TEXT("Raise")) == INDEX_NONE);
		CHECK(AccessoryMesh.GetPositions()[0].Z == 0.f);
	}

	SECTION("InvalidLODIsEmpty")
	{
		const Chaos::FClothingSimulationDefaultAccessoryMesh AccessoryMesh = Mesh.GetDefaultAccessoryMesh(5);
		CHECK(AccessoryMesh.GetNumPoints() == 0);
		CHECK(AccessoryMesh.GetPositions().IsEmpty());
		CHECK(AccessoryMesh.GetNormals().IsEmpty());
		CHECK(AccessoryMesh.GetAllMorphTargetNames().IsEmpty());
		CHECK(AccessoryMesh.FindMorphTargetByName(TEXT("Raise")) == INDEX_NONE);
	}
}

// Test: Morph target application on the accessory mesh and the mesh wrapper
// Setup: LOD 1 morph target raising vertex 4 by 2 cm, applied to copies of the LOD positions and normals
// Verify: Weight scales the deltas; zero weight, unknown targets, mismatched delta arrays and invalid LODs leave the inputs untouched
TEST_CASE("DeformableAccessoryMeshMorphTarget", "[ChaosDeformable][AccessoryMesh][MorphTarget][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	FFakeSimulationMesh Mesh = MakeAccessoryTestMesh();
	TArray<FSolverVec3> Positions;
	TArray<FSolverVec3> Normals;
	MakeAccessoryTestInputs(Mesh, 1, Positions, Normals);
	const TArray<FSolverVec3> SourcePositions = Positions;
	const TArray<FSolverVec3> SourceNormals = Normals;

	SECTION("WeightScalesDeltas")
	{
		const float Weight = GENERATE(1.f, 0.5f, -1.f);
		Mesh.GetDefaultAccessoryMesh(1).ApplyMorphTarget(0, Weight, Positions, Normals);
		INFO("Weight = " << Weight);
		CHECK_THAT(Positions[AccessoryTestMorphVertex].Z, Catch::Matchers::WithinAbs(5.f + 2.f * Weight, 1.e-5f));
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			if (Index != AccessoryTestMorphVertex)
			{
				CHECK(Positions[Index] == SourcePositions[Index]);
			}
		}
		// Zero tangent deltas keep the unit normal
		CHECK((Normals[AccessoryTestMorphVertex] - FSolverVec3(0.f, 0.f, 1.f)).Size() < 1.e-5f);
	}

	SECTION("TangentDeltaRenormalizesNormal")
	{
		Mesh.GetLOD(1).MorphTargetTangentZDeltas[0][0] = FVector3f(1.f, 0.f, 0.f);
		Mesh.GetDefaultAccessoryMesh(1).ApplyMorphTarget(0, 1.f, Positions, Normals);
		const FSolverVec3 Expected = FSolverVec3(1.f, 0.f, 1.f).GetSafeNormal();
		CHECK((Normals[AccessoryTestMorphVertex] - Expected).Size() < 1.e-5f);
	}

	SECTION("ZeroWeightIsNoOp")
	{
		Mesh.GetDefaultAccessoryMesh(1).ApplyMorphTarget(0, 0.f, Positions, Normals);
		CHECK(AreAccessoryTestArraysEqual(Positions, SourcePositions));
		CHECK(AreAccessoryTestArraysEqual(Normals, SourceNormals));
	}

	SECTION("UnknownMorphTargetIsNoOp")
	{
		Mesh.GetDefaultAccessoryMesh(1).ApplyMorphTarget(INDEX_NONE, 1.f, Positions, Normals);
		Mesh.GetDefaultAccessoryMesh(1).ApplyMorphTarget(3, 1.f, Positions, Normals);
		CHECK(AreAccessoryTestArraysEqual(Positions, SourcePositions));
	}

	SECTION("MismatchedIndicesIsNoOp")
	{
		Mesh.GetLOD(1).MorphTargetIndices[0].Add(0);
		Mesh.GetDefaultAccessoryMesh(1).ApplyMorphTarget(0, 1.f, Positions, Normals);
		CHECK(AreAccessoryTestArraysEqual(Positions, SourcePositions));
	}

	SECTION("MismatchedTangentDeltasIsNoOp")
	{
		Mesh.GetLOD(1).MorphTargetTangentZDeltas[0].Reset();
		Mesh.GetDefaultAccessoryMesh(1).ApplyMorphTarget(0, 1.f, Positions, Normals);
		CHECK(AreAccessoryTestArraysEqual(Positions, SourcePositions));
	}

	SECTION("MeshWrapperForwardsToDefaultAccessoryMesh")
	{
		Mesh.ApplyMorphTarget(1, 0, 0.5f, Positions, Normals);
		CHECK_THAT(Positions[AccessoryTestMorphVertex].Z, Catch::Matchers::WithinAbs(6.f, 1.e-5f));
	}

	SECTION("MeshWrapperInvalidLODIsNoOp")
	{
		Mesh.ApplyMorphTarget(7, 0, 1.f, Positions, Normals);
		CHECK(AreAccessoryTestArraysEqual(Positions, SourcePositions));
	}

	SECTION("MorphTargetOnOtherLODIsNoOp")
	{
		// LOD 0 has no morph target 0, the lookup is per LOD
		Mesh.ApplyMorphTarget(0, 0, 1.f, Positions, Normals);
		CHECK(AreAccessoryTestArraysEqual(Positions, SourcePositions));
	}
}

// Test: Morph target whose vertex indices point past the positions being morphed
// Setup: LOD 1 morph target index set to 100 on a 9 vertex LOD
// Verify: The out of range vertex is skipped, the valid positions are untouched
// Candidate bug: ApplyMorphTargetInternal writes InOutPositions[MorphTargetIndices[i]] with no range check (ChaosClothingSimulationAccessoryMesh.cpp), so a stale or foreign morph target writes out of bounds
TEST_CASE("DeformableAccessoryMeshMorphTargetOutOfRange", "[ChaosDeformable][AccessoryMesh][MorphTarget][.][CandidateBug]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	FFakeSimulationMesh Mesh = MakeAccessoryTestMesh();
	Mesh.GetLOD(1).MorphTargetIndices[0][0] = 100;
	TArray<FSolverVec3> Positions;
	TArray<FSolverVec3> Normals;
	MakeAccessoryTestInputs(Mesh, 1, Positions, Normals);
	const TArray<FSolverVec3> SourcePositions = Positions;

	Mesh.GetDefaultAccessoryMesh(1).ApplyMorphTarget(0, 1.f, Positions, Normals);
	CHECK(AreAccessoryTestArraysEqual(Positions, SourcePositions));
}
