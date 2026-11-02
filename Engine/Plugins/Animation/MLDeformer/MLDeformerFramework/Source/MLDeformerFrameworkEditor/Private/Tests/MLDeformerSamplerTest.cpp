// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BoneWeights.h"
#include "MLDeformerSampler.h"
#include "Math/Transform.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"

namespace UE::MLDeformer::Tests
{
	class FTestSampler : public FMLDeformerSampler
	{
	public:
		using FMLDeformerSampler::CalcDualQuaternionDelta;
		using FMLDeformerSampler::CalcInverseSkinningTransform;

		void SetBoneMatrices(const TArray<FMatrix44f>& InBoneMatrices)
		{
			BoneMatrices = InBoneMatrices;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMLDeformerSamplerSkinWeightsTest, "MLDeformer.Sampler.SkinWeightFormats", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

	bool FMLDeformerSamplerSkinWeightsTest::RunTest(const FString& Parameters)
	{
		const FQuat4f Rotation(FVector3f(0.0f, 0.0f, 1.0f), FMath::DegreesToRadians(35.0f));
		const TArray<FMatrix44f> BoneMatrices =
		{
			FTransform3f(Rotation, FVector3f(2.0f, 4.0f, 6.0f)).ToMatrixWithScale(),
			FTransform3f(Rotation, FVector3f(-4.0f, 1.0f, 3.0f)).ToMatrixWithScale()
		};
		FTestSampler Sampler;
		Sampler.SetBoneMatrices(BoneMatrices);

		FSkeletalMeshLODRenderData LODData(false);
		LODData.RenderSections.SetNum(2);
		LODData.RenderSections[0].NumVertices = 2;
		LODData.RenderSections[0].BoneMap = { 0, 1 };
		LODData.RenderSections[1].BaseVertexIndex = 2;
		LODData.RenderSections[1].NumVertices = 2;
		LODData.RenderSections[1].BoneMap = { 1, 0 };

		TArray<FSkinWeightInfo> VertexWeights;
		VertexWeights.SetNumZeroed(4);
		for (int32 VertexIndex = 0; VertexIndex < VertexWeights.Num(); ++VertexIndex)
		{
			VertexWeights[VertexIndex].InfluenceBones[0] = 0;
			VertexWeights[VertexIndex].InfluenceBones[1] = 1;
			VertexWeights[VertexIndex].InfluenceWeights[0] = VertexIndex % 2 == 0 ? 65535 : 49151;
			VertexWeights[VertexIndex].InfluenceWeights[1] = VertexIndex % 2 == 0 ? 0 : 16384;
		}

		const FVector3f UnskinnedPosition(3.0f, 5.0f, 7.0f);
		const FVector3f WorldDelta(0.25f, -0.5f, 0.75f);
		const FVector3f ExpectedDualQuaternionDelta = Rotation.UnrotateVector(WorldDelta);
		for (const int32 MaxInfluences : { 4, 12 })
		{
			for (const bool bUse16BitBoneIndex : { false, true })
			{
				for (const bool bUse16BitBoneWeight : { false, true })
				{
					FSkinWeightVertexBuffer SkinWeights;
					SkinWeights.SetNeedsCPUAccess(true);
					SkinWeights.SetMaxBoneInfluences(MaxInfluences);
					SkinWeights.SetUse16BitBoneIndex(bUse16BitBoneIndex);
					SkinWeights.SetUse16BitBoneWeight(bUse16BitBoneWeight);
					SkinWeights = VertexWeights;

					for (int32 VertexIndex = 0; VertexIndex < VertexWeights.Num(); ++VertexIndex)
					{
						const TArray<FBoneIndexType>& BoneMap = LODData.RenderSections[VertexIndex / 2].BoneMap;
						const float FirstWeight = static_cast<float>(SkinWeights.GetBoneWeight(VertexIndex, 0)) * UE::AnimationCore::InvMaxRawBoneWeightFloat;
						const float SecondWeight = static_cast<float>(SkinWeights.GetBoneWeight(VertexIndex, 1)) * UE::AnimationCore::InvMaxRawBoneWeightFloat;
						const FMatrix44f SkinningTransform = BoneMatrices[BoneMap[0]] * FirstWeight + BoneMatrices[BoneMap[1]] * SecondWeight;
						const FVector3f SkinnedPosition = SkinningTransform.TransformPosition(UnskinnedPosition);
						const FMatrix44f InverseSkinningTransform = Sampler.CalcInverseSkinningTransform(VertexIndex, LODData, SkinWeights);
						TestTrue(TEXT("Inverse skinning recovers the unskinned position"), FVector3f(InverseSkinningTransform.TransformPosition(SkinnedPosition)).Equals(UnskinnedPosition, 1.0e-4f));
						TestTrue(TEXT("Dual quaternion delta uses the weighted bone rotation"), Sampler.CalcDualQuaternionDelta(VertexIndex, WorldDelta, LODData, SkinWeights).Equals(ExpectedDualQuaternionDelta, 1.0e-4f));
					}
				}
			}
		}
		return !HasAnyErrors();
	}
}

#endif
