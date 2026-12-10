// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ClothingSystemRuntimeTypes.h"
#include "Misc/AutomationTest.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "SkeletalRenderPublic.h"
#include "SkinnedMeshCPUSkinning.h"

namespace UE::SkinnedMesh::Tests
{
namespace
{
	constexpr int32 NumTestVertices = 3;
	constexpr uint32 NumTestTexCoords = 1;
	constexpr uint32 NumTestBoneInfluences = 4;
	constexpr uint16 FullWeight = 65535;
	constexpr float PositionTolerance = 1.e-3f;
	constexpr float BlendTolerance = 1.e-2f;
	constexpr float TangentTolerance = 2.f / 127.f;

	const FVector3f TestPositions[NumTestVertices] =
	{
		FVector3f(0.f, 0.f, 0.f),
		FVector3f(1.f, 2.f, 3.f),
		FVector3f(-4.f, 5.f, -6.f),
	};

	const FVector2f TestUVs[NumTestVertices] =
	{
		FVector2f(0.f, 0.f),
		FVector2f(0.5f, 0.25f),
		FVector2f(1.f, 0.75f),
	};

	FSkinWeightInfo MakeSkinWeights(FBoneIndexType BoneA, uint16 WeightA, FBoneIndexType BoneB, uint16 WeightB)
	{
		FSkinWeightInfo Info = {};
		Info.InfluenceBones[0] = BoneA;
		Info.InfluenceWeights[0] = WeightA;
		Info.InfluenceBones[1] = BoneB;
		Info.InfluenceWeights[1] = WeightB;
		return Info;
	}

	/** Adds a LOD with one section, NumTestVertices vertices, two section bones, CPU-only buffers (no RHI resources). */
	void InitTestRenderData(FSkeletalMeshRenderData& RenderData, FSkinWeightVertexBuffer& Weights, const FSkinWeightInfo& VertexWeights, bool bNeedsCPUAccess = true)
	{
		const bool bAddRef = true;
		FSkeletalMeshLODRenderData& LOD = *new FSkeletalMeshLODRenderData(bAddRef);
		RenderData.LODRenderData.Add(&LOD);

		const TArray<FVector3f> Positions(TestPositions, NumTestVertices);
		LOD.StaticVertexBuffers.PositionVertexBuffer.Init(Positions, bNeedsCPUAccess);

		FStaticMeshVertexBuffer& StaticMeshVertexBuffer = LOD.StaticVertexBuffers.StaticMeshVertexBuffer;
		StaticMeshVertexBuffer.Init(NumTestVertices, NumTestTexCoords, bNeedsCPUAccess);
		for (int32 VertexIndex = 0; VertexIndex < NumTestVertices; ++VertexIndex)
		{
			StaticMeshVertexBuffer.SetVertexTangents(VertexIndex, FVector3f::XAxisVector, FVector3f::YAxisVector, FVector3f::ZAxisVector);
			StaticMeshVertexBuffer.SetVertexUV(VertexIndex, 0, TestUVs[VertexIndex]);
		}

		FSkelMeshRenderSection& Section = LOD.RenderSections.AddDefaulted_GetRef();
		Section.BaseVertexIndex = 0;
		Section.NumVertices = NumTestVertices;
		Section.BoneMap = FSkelMeshBoneMap(TArray<FBoneIndexType>{ 0, 1 });

		TArray<FSkinWeightInfo> WeightInfos;
		WeightInfos.Init(VertexWeights, NumTestVertices);
		Weights.SetNeedsCPUAccess(bNeedsCPUAccess);
		Weights.SetMaxBoneInfluences(NumTestBoneInfluences);
		Weights.SetUse16BitBoneWeight(true);
		Weights = WeightInfos;
	}

	/** Adds a cloth mapping LOD to the section of LODIndex that maps every vertex onto the simulated triangle (0, 1, 2) at BaryCoordsAndDist, blended in fully. */
	void AddTestClothMapping(FSkeletalMeshRenderData& RenderData, int32 LODIndex, const FVector4f& BaryCoordsAndDist)
	{
		FMeshToMeshVertData VertData;
		VertData.PositionBaryCoordsAndDist = BaryCoordsAndDist;
		VertData.NormalBaryCoordsAndDist = BaryCoordsAndDist;
		VertData.TangentBaryCoordsAndDist = BaryCoordsAndDist;
		VertData.SourceMeshVertIndices[0] = 0;
		VertData.SourceMeshVertIndices[1] = 1;
		VertData.SourceMeshVertIndices[2] = 2;
		VertData.SourceMeshVertIndices[3] = 0;

		FSkelMeshRenderSection& Section = RenderData.LODRenderData[LODIndex].RenderSections[0];
		Section.CorrespondClothAssetIndex = 0;
		Section.ClothMappingDataLODs.AddDefaulted_GetRef().Init(VertData, NumTestVertices);
	}

	TArray<FFinalSkinVertex> SkinTestLOD(const FSkeletalMeshRenderData& RenderData, const FSkinWeightVertexBuffer& Weights, TConstArrayView<FMatrix44f> ReferenceToLocal, TOptional<FCPUSkinningCloth> Cloth = {}, int32 LODIndex = 0)
	{
		const FMorphTargetWeightMap NoMorphTargets;

		const FCPUSkinningInputs Inputs{
			.RenderData = RenderData,
			.LODIndex = LODIndex,
			.Weights = Weights,
			.ReferenceToLocal = ReferenceToLocal,
			.ActiveMorphTargets = NoMorphTargets,
			.Cloth = Cloth,
		};

		TArray<FFinalSkinVertex> Vertices;
		SkinVertices(Inputs, Vertices);
		return Vertices;
	}

	FMatrix44f MakeTranslation(const FVector3f& Translation)
	{
		FMatrix44f Matrix = FMatrix44f::Identity;
		Matrix.M[3][0] = Translation.X;
		Matrix.M[3][1] = Translation.Y;
		Matrix.M[3][2] = Translation.Z;
		return Matrix;
	}

	void TestSkinnedVertices(FAutomationTestBase& Test, const TArray<FFinalSkinVertex>& Vertices, const FVector3f& ExpectedOffset, float Tolerance)
	{
		if (!Test.TestEqual(TEXT("Output vertex count"), Vertices.Num(), NumTestVertices))
		{
			return;
		}

		for (int32 VertexIndex = 0; VertexIndex < NumTestVertices; ++VertexIndex)
		{
			const FFinalSkinVertex& Vertex = Vertices[VertexIndex];
			const FVector2D& UV = Vertex.TextureCoordinates[0];
			const FVector2f& ExpectedUV = TestUVs[VertexIndex];
			Test.TestEqual(*FString::Printf(TEXT("Position %d"), VertexIndex), FVector(Vertex.Position), FVector(TestPositions[VertexIndex] + ExpectedOffset), Tolerance);
			Test.TestEqual(*FString::Printf(TEXT("TangentX %d"), VertexIndex), FVector(Vertex.TangentX.ToFVector3f()), FVector::XAxisVector, TangentTolerance);
			Test.TestEqual(*FString::Printf(TEXT("TangentY %d"), VertexIndex), FVector(Vertex.GetTangentY()), FVector::YAxisVector, TangentTolerance);
			Test.TestEqual(*FString::Printf(TEXT("TangentZ %d"), VertexIndex), FVector(Vertex.TangentZ.ToFVector3f()), FVector::ZAxisVector, TangentTolerance);
			Test.TestEqual(*FString::Printf(TEXT("UV0 %d"), VertexIndex), FVector(UV.X, UV.Y, 0.0), FVector(ExpectedUV.X, ExpectedUV.Y, 0.0f), PositionTolerance);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCPUSkinningIdentityTest,
	"System.Engine.SkinnedMesh.CPUSkinning.Identity",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCPUSkinningIdentityTest::RunTest(const FString& Parameters)
{
	FSkeletalMeshRenderData RenderData;
	FSkinWeightVertexBuffer Weights;
	InitTestRenderData(RenderData, Weights, MakeSkinWeights(0, FullWeight, 1, 0));

	const FMatrix44f ReferenceToLocal[] = { FMatrix44f::Identity, FMatrix44f::Identity };
	TestSkinnedVertices(*this, SkinTestLOD(RenderData, Weights, ReferenceToLocal), FVector3f::ZeroVector, PositionTolerance);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCPUSkinningSingleBoneTest,
	"System.Engine.SkinnedMesh.CPUSkinning.SingleBone",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCPUSkinningSingleBoneTest::RunTest(const FString& Parameters)
{
	FSkeletalMeshRenderData RenderData;
	FSkinWeightVertexBuffer Weights;
	InitTestRenderData(RenderData, Weights, MakeSkinWeights(1, FullWeight, 0, 0));

	const FVector3f Offset(10.f, -20.f, 30.f);
	const FMatrix44f ReferenceToLocal[] = { FMatrix44f::Identity, MakeTranslation(Offset) };
	TestSkinnedVertices(*this, SkinTestLOD(RenderData, Weights, ReferenceToLocal), Offset, PositionTolerance);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCPUSkinningTwoBoneBlendTest,
	"System.Engine.SkinnedMesh.CPUSkinning.TwoBoneBlend",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCPUSkinningTwoBoneBlendTest::RunTest(const FString& Parameters)
{
	FSkeletalMeshRenderData RenderData;
	FSkinWeightVertexBuffer Weights;
	constexpr uint16 HalfWeightA = 32768;
	constexpr uint16 HalfWeightB = FullWeight - HalfWeightA;
	InitTestRenderData(RenderData, Weights, MakeSkinWeights(0, HalfWeightA, 1, HalfWeightB));
	TestEqual(TEXT("Stored second weight"), Weights.GetBoneWeight(0, 1), HalfWeightB);

	const FVector3f Offset(10.f, 0.f, 0.f);
	const FMatrix44f ReferenceToLocal[] = { FMatrix44f::Identity, MakeTranslation(Offset) };
	TestSkinnedVertices(*this, SkinTestLOD(RenderData, Weights, ReferenceToLocal), Offset * 0.5f, BlendTolerance);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCPUSkinningWithoutCPUDataTest,
	"System.Engine.SkinnedMesh.CPUSkinning.WithoutCPUData",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCPUSkinningWithoutCPUDataTest::RunTest(const FString& Parameters)
{
	if (GIsEditor)
	{
		AddInfo(TEXT("Skipped: the editor keeps CPU vertex data for every LOD, run outside the editor."));
		return true;
	}

	const bool bNeedsCPUAccess = false;
	FSkeletalMeshRenderData RenderData;
	FSkinWeightVertexBuffer Weights;
	InitTestRenderData(RenderData, Weights, MakeSkinWeights(0, FullWeight, 1, 0), bNeedsCPUAccess);
	TestFalse(TEXT("The LOD keeps no CPU vertex data"), RenderData.LODRenderData[0].StaticVertexBuffers.StaticMeshVertexBuffer.GetAllowCPUAccess());

	const FMatrix44f ReferenceToLocal[] = { FMatrix44f::Identity, FMatrix44f::Identity };
	TestTrue(TEXT("Outside the editor, a LOD without CPU vertex data skins no vertices"), SkinTestLOD(RenderData, Weights, ReferenceToLocal).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCPUSkinningClothSimDataTest,
	"System.Engine.SkinnedMesh.CPUSkinning.ClothSimData",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCPUSkinningClothSimDataTest::RunTest(const FString& Parameters)
{
	FSkeletalMeshRenderData RenderData;
	FSkinWeightVertexBuffer Weights;
	InitTestRenderData(RenderData, Weights, MakeSkinWeights(0, FullWeight, 1, 0));

	const FVector4f FirstCorner(1.f, 0.f, 0.f, 0.f);
	const int32 SkinnedLODIndex = 0;
	AddTestClothMapping(RenderData, SkinnedLODIndex, FirstCorner);
	AddTestClothMapping(RenderData, SkinnedLODIndex, FirstCorner);

	const FMatrix44f ReferenceToLocal[] = { FMatrix44f::Identity, FMatrix44f::Identity };
	const int32 ClothAssetIndex = 0;

	// An entry without simulated positions leaves the section bone skinned.
	{
		TMap<int32, FClothSimulData> SimulationData;
		SimulationData.Add(ClothAssetIndex);

		const FCPUSkinningCloth Cloth{ .SimulationData = SimulationData, .WorldToLocal = FMatrix::Identity, .WorldScale = FVector::OneVector, .BlendWeight = 1.0f };
		TestSkinnedVertices(*this, SkinTestLOD(RenderData, Weights, ReferenceToLocal, Cloth), FVector3f::ZeroVector, PositionTolerance);
	}

	// Collapsed tangent endpoints have no direction: the vertices move to the simulated position and keep their skinned tangents.
	{
		const FVector3f SimulatedPosition(5.f, 5.f, 5.f);
		TMap<int32, FClothSimulData> SimulationData;
		FClothSimulData& Collapsed = SimulationData.Add(ClothAssetIndex);
		Collapsed.Positions.Init(SimulatedPosition, NumTestVertices);
		Collapsed.Normals.Init(FVector3f::ZeroVector, NumTestVertices);
		Collapsed.LODIndex = 0;

		const FCPUSkinningCloth Cloth{ .SimulationData = SimulationData, .WorldToLocal = FMatrix::Identity, .WorldScale = FVector::OneVector, .BlendWeight = 1.0f };
		const TArray<FFinalSkinVertex> Vertices = SkinTestLOD(RenderData, Weights, ReferenceToLocal, Cloth);
		TestEqual(TEXT("Collapsed cloth: output vertex count"), Vertices.Num(), NumTestVertices);

		for (const FFinalSkinVertex& Vertex : Vertices)
		{
			TestEqual(TEXT("Collapsed cloth: simulated position"), FVector(Vertex.Position), FVector(SimulatedPosition), PositionTolerance);
			TestEqual(TEXT("Collapsed cloth: skinned TangentX"), FVector(Vertex.TangentX.ToFVector3f()), FVector::XAxisVector, TangentTolerance);
			TestEqual(TEXT("Collapsed cloth: skinned TangentZ"), FVector(Vertex.TangentZ.ToFVector3f()), FVector::ZAxisVector, TangentTolerance);
		}
	}

	for (const int32 SimulationLODIndex : { int32(INDEX_NONE), 1 })
	{
		TMap<int32, FClothSimulData> SimulationData;
		FClothSimulData& OtherLOD = SimulationData.Add(ClothAssetIndex);
		OtherLOD.Positions.Init(FVector3f(5.f, 5.f, 5.f), NumTestVertices);
		OtherLOD.Normals.Init(FVector3f::ZAxisVector, NumTestVertices);
		OtherLOD.LODIndex = SimulationLODIndex;

		const FCPUSkinningCloth Cloth{ .SimulationData = SimulationData, .WorldToLocal = FMatrix::Identity, .WorldScale = FVector::OneVector, .BlendWeight = 1.0f };
		TestSkinnedVertices(*this, SkinTestLOD(RenderData, Weights, ReferenceToLocal, Cloth), FVector3f::ZeroVector, PositionTolerance);
	}

	{
		FSkeletalMeshRenderData FourLODs;
		FSkinWeightVertexBuffer FourLODWeights;
		const int32 NumLODs = 4;
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			InitTestRenderData(FourLODs, FourLODWeights, MakeSkinWeights(0, FullWeight, 1, 0));
		}

		const int32 BiasedLODIndex = 3;
		const FVector4f SecondCorner(0.f, 1.f, 0.f, 0.f);
		const FVector4f ThirdCorner(0.f, 0.f, 1.f, 0.f);
		AddTestClothMapping(FourLODs, BiasedLODIndex, FirstCorner);
		AddTestClothMapping(FourLODs, BiasedLODIndex, SecondCorner);
		AddTestClothMapping(FourLODs, BiasedLODIndex, ThirdCorner);

		const FVector3f SimulatedCorners[NumTestVertices] = { FVector3f(5.f, 5.f, 5.f), FVector3f(6.f, 7.f, 8.f), FVector3f(9.f, 10.f, 11.f) };
		TMap<int32, FClothSimulData> SimulationData;
		FClothSimulData& SimulatedLOD = SimulationData.Add(ClothAssetIndex);
		SimulatedLOD.Positions = TArray<FVector3f>(SimulatedCorners, NumTestVertices);
		SimulatedLOD.Normals.Init(FVector3f::ZAxisVector, NumTestVertices);
		SimulatedLOD.LODIndex = 1;

		const FCPUSkinningCloth Cloth{ .SimulationData = SimulationData, .WorldToLocal = FMatrix::Identity, .WorldScale = FVector::OneVector, .BlendWeight = 1.0f };
		const TArray<FFinalSkinVertex> Vertices = SkinTestLOD(FourLODs, FourLODWeights, ReferenceToLocal, Cloth, BiasedLODIndex);
		TestEqual(TEXT("Biased cloth: output vertex count"), Vertices.Num(), NumTestVertices);

		for (const FFinalSkinVertex& Vertex : Vertices)
		{
			TestEqual(TEXT("Biased cloth: position of the third corner"), FVector(Vertex.Position), FVector(SimulatedCorners[2]), PositionTolerance);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCPUSkinningMorphNormalTest,
	"System.Engine.SkinnedMesh.CPUSkinning.MorphNormal",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCPUSkinningMorphNormalTest::RunTest(const FString& Parameters)
{
	const FVector3f BaseNormal = FVector3f::ZAxisVector;
	const FVector3f DeltaX = FVector3f::XAxisVector;
	const FVector3f DeltaNegY = -FVector3f::YAxisVector;
	const float NormalTolerance = 1.e-4f;

	{
		FMorphNormalBlend Blend;
		Blend.Add(-FVector3f::ZAxisVector, 1.0f);
		const FVector3f Normal = Blend.Resolve(BaseNormal);
		TestFalse(TEXT("A delta cancelling the normal gives no NaN"), Normal.ContainsNaN());
		TestEqual(TEXT("A delta cancelling the normal keeps the base normal"), FVector(Normal), FVector(BaseNormal), NormalTolerance);
	}

	{
		FMorphNormalBlend ForwardBlend;
		ForwardBlend.Add(DeltaX, 1.0f);
		ForwardBlend.Add(DeltaNegY, 1.0f);

		FMorphNormalBlend ReverseBlend;
		ReverseBlend.Add(DeltaNegY, 1.0f);
		ReverseBlend.Add(DeltaX, 1.0f);

		const FVector3f Expected = (BaseNormal + (DeltaX + DeltaNegY) * 0.5f).GetSafeNormal();
		TestEqual(TEXT("Morphs blend in any order"), FVector(ForwardBlend.Resolve(BaseNormal)), FVector(ReverseBlend.Resolve(BaseNormal)), NormalTolerance);
		TestEqual(TEXT("Deltas add up first, scaled by the absolute weights past one"), FVector(ForwardBlend.Resolve(BaseNormal)), FVector(Expected), NormalTolerance);
	}

	{
		FMorphNormalBlend DoubleNegative;
		DoubleNegative.Add(DeltaX, -2.0f);

		FMorphNormalBlend SingleNegative;
		SingleNegative.Add(DeltaX, -1.0f);

		const FVector3f Expected = (BaseNormal - DeltaX).GetSafeNormal();
		TestEqual(TEXT("A negative weight past one is bounded"), FVector(DoubleNegative.Resolve(BaseNormal)), FVector(Expected), NormalTolerance);
		TestEqual(TEXT("Weights -2 and -1 bend the normal alike"), FVector(DoubleNegative.Resolve(BaseNormal)), FVector(SingleNegative.Resolve(BaseNormal)), NormalTolerance);
	}

	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS
