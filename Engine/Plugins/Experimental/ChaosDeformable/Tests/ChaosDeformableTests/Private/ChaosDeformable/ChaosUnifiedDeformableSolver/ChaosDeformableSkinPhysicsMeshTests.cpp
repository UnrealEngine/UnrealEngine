// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "ChaosCloth/ChaosClothingSolverUtils.h"
#include "ClothVertBoneData.h"
#include "Containers/Array.h"
#include "Math/Matrix.h"
#include "Math/Transform.h"
#include "Math/TranslationMatrix.h"
#include "Math/Vector.h"
#include "Tests/EnsureScope.h"

namespace ChaosDeformableTests::Private
{
	constexpr float SkinPhysicsMeshTolerance = 1.e-4f;

	/** Three single influence vertices bound to bone map entries 0, 1 and 2. */
	struct FSkinPhysicsMeshScene
	{
		FSkinPhysicsMeshScene()
		{
			Positions = { FVector3f(1.f, 0.f, 0.f), FVector3f(0.f, 1.f, 0.f), FVector3f(0.f, 0.f, 1.f) };
			Normals.Init(FVector3f::ZAxisVector, Positions.Num());
			BoneData.SetNum(Positions.Num());
			for (int32 Index = 0; Index < BoneData.Num(); ++Index)
			{
				BoneData[Index].NumInfluences = 1;
				BoneData[Index].BoneIndices[0] = (uint16)Index;
				BoneData[Index].BoneWeights[0] = 1.f;
			}
			BoneMap = { 0, 1, 2 };
		}

		/** The skeleton mismatch ensure fires once per process, so it is captured here and only counted by the caller. */
		TArray<Chaos::Softs::FSolverVec3> Skin(TConstArrayView<FMatrix44f> RefToLocalMatrices, bool bEnableISPC, int32* OutNumEnsures = nullptr) const
		{
			FEnsureScopeNoBreak EnsureScope;
			const FScopedCVar ISPCCVar(TEXT("p.Chaos.SkinPhysicsMesh.ISPC"), bEnableISPC ? TEXT("1") : TEXT("0"));
			TArray<Chaos::Softs::FSolverVec3> OutPositions;
			TArray<Chaos::Softs::FSolverVec3> OutNormals;
			OutPositions.SetNumZeroed(Positions.Num());
			OutNormals.SetNumZeroed(Positions.Num());
			Chaos::ClothingSolverUtils::SkinPhysicsMesh(OutPositions, OutNormals, Positions, Normals, BoneData, BoneMap, RefToLocalMatrices, FTransform3f::Identity, TEXT("SkinPhysicsMeshTest"));
			if (OutNumEnsures)
			{
				*OutNumEnsures = EnsureScope.GetCount();
			}
			return OutPositions;
		}

		TArray<FVector3f> Positions;
		TArray<FVector3f> Normals;
		TArray<FClothVertBoneData> BoneData;
		TArray<int32> BoneMap;
	};

	bool AreAllFiniteSkinned(const TArray<Chaos::Softs::FSolverVec3>& Positions)
	{
		for (const Chaos::Softs::FSolverVec3& Position : Positions)
		{
			if (!FMath::IsFinite(Position.X) || !FMath::IsFinite(Position.Y) || !FMath::IsFinite(Position.Z))
			{
				return false;
			}
		}
		return true;
	}
}

TEST_CASE("ClothingSolverUtilsSkinPhysicsMesh", "[ChaosDeformable][Skinning][unit]")
{
	using namespace ChaosDeformableTests::Private;

	const FSkinPhysicsMeshScene Scene;
	const FMatrix44f MoveX(FTranslationMatrix44f(FVector3f(10.f, 0.f, 0.f)));
	const FMatrix44f MoveY(FTranslationMatrix44f(FVector3f(0.f, 10.f, 0.f)));
	const FMatrix44f MoveZ(FTranslationMatrix44f(FVector3f(0.f, 0.f, 10.f)));

	SECTION("EnoughMatrices")
	{
		const TArray<FMatrix44f> Matrices = { MoveX, MoveY, MoveZ };
		const TArray<Chaos::Softs::FSolverVec3> Skinned = Scene.Skin(Matrices, /*bEnableISPC =*/ false);
		REQUIRE(Skinned.Num() == 3);
		CHECK(Skinned[0].Equals(FVector3f(11.f, 0.f, 0.f), SkinPhysicsMeshTolerance));
		CHECK(Skinned[1].Equals(FVector3f(0.f, 11.f, 0.f), SkinPhysicsMeshTolerance));
		CHECK(Skinned[2].Equals(FVector3f(0.f, 0.f, 11.f), SkinPhysicsMeshTolerance));
	}

	// A bone map built against a larger skeleton than the one providing the matrices used to read past them
	SECTION("MissingMatricesSkinInBindPose")
	{
		const TArray<FMatrix44f> Matrices = { MoveX, MoveY };  // Bone map entry 2 has no matrix
		int32 NumEnsures = 0;
		const TArray<Chaos::Softs::FSolverVec3> Skinned = Scene.Skin(Matrices, /*bEnableISPC =*/ false, &NumEnsures);
		INFO("Skeleton mismatch ensures in this call: " << NumEnsures << " (the ensure only fires the first time in a process)");
		REQUIRE(Skinned.Num() == 3);
		CHECK(AreAllFiniteSkinned(Skinned));
		CHECK(Skinned[0].Equals(FVector3f(11.f, 0.f, 0.f), SkinPhysicsMeshTolerance));
		CHECK(Skinned[1].Equals(FVector3f(0.f, 11.f, 0.f), SkinPhysicsMeshTolerance));
		INFO("Vertex 2 = (" << Skinned[2].X << ", " << Skinned[2].Y << ", " << Skinned[2].Z << ")");
		CHECK(Skinned[2].Equals(Scene.Positions[2], SkinPhysicsMeshTolerance));
	}

#if INTEL_ISPC
	SECTION("MissingMatricesISPCMatchesCpp")
	{
		const TArray<FMatrix44f> Matrices = { MoveX, MoveY };
		const TArray<Chaos::Softs::FSolverVec3> Cpp = Scene.Skin(Matrices, /*bEnableISPC =*/ false);
		const TArray<Chaos::Softs::FSolverVec3> ISPC = Scene.Skin(Matrices, /*bEnableISPC =*/ true);
		REQUIRE(Cpp.Num() == ISPC.Num());
		for (int32 Index = 0; Index < Cpp.Num(); ++Index)
		{
			INFO("Vertex " << Index);
			CHECK(Cpp[Index].Equals(ISPC[Index], SkinPhysicsMeshTolerance));
		}
	}
#endif
}
