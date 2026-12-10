// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "MeshUtilities.h"
#include "Modules/ModuleManager.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkinWeightProfile.h"
#include "SkeletalMeshTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSkinWeightProfileUnifiedBoneIndicesTest,
	"System.Engine.SkinWeightProfile.UnifiedBoneIndices",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkinWeightProfileUnifiedBoneIndicesTest::RunTest(const FString& Parameters)
{
	// Two sections with different bone maps; unified index = position in UnifiedToSkeleton.
	const TArray<uint16> UnifiedToSkeleton = { 5, 2, 7, 9 };
	const FSkeletalMeshUnifiedBoneIndices UnifiedBoneIndices(UnifiedToSkeleton);

	FSkeletalMeshLODModel LODModel;
	{
		const auto AddSection = [&LODModel](TArray<FBoneIndexType> BoneMap, TConstArrayView<TPair<uint8, uint8>> LocalBonePairs)
		{
			FSkelMeshSection& Section = LODModel.Sections.AddDefaulted_GetRef();
			Section.BoneMap = MoveTemp(BoneMap);
			Section.BaseVertexIndex = LODModel.NumVertices;
			Section.MaxBoneInfluences = 2;

			for (const TPair<uint8, uint8>& LocalBones : LocalBonePairs)
			{
				FSoftSkinVertex& Vertex = Section.SoftVertices.AddZeroed_GetRef();
				Vertex.InfluenceBones[0] = LocalBones.Key;
				Vertex.InfluenceBones[1] = LocalBones.Value;
				Vertex.InfluenceWeights[0] = 32768;
				Vertex.InfluenceWeights[1] = 32767;
			}

			Section.NumVertices = Section.SoftVertices.Num();
			LODModel.NumVertices += Section.NumVertices;
		};

		const TPair<uint8, uint8> Section0Bones[] = { { 0, 1 }, { 1, 0 } };
		const TPair<uint8, uint8> Section1Bones[] = { { 0, 1 }, { 1, 0 } };
		AddSection({ 2, 5 }, Section0Bones);
		AddSection({ 9, 7 }, Section1Bones);
	}

	// Profile weights are authored in each section's bone map, like the imported mesh data.
	TArray<FRawSkinWeight> SameWeights;
	for (const FSkelMeshSection& Section : LODModel.Sections)
	{
		for (const FSoftSkinVertex& Vertex : Section.SoftVertices)
		{
			FRawSkinWeight& Weight = SameWeights.AddZeroed_GetRef();
			FMemory::Memcpy(Weight.InfluenceBones, Vertex.InfluenceBones, sizeof(Weight.InfluenceBones));
			FMemory::Memcpy(Weight.InfluenceWeights, Vertex.InfluenceWeights, sizeof(Weight.InfluenceWeights));
		}
	}

	IMeshUtilities& MeshUtilities = FModuleManager::Get().LoadModuleChecked<IMeshUtilities>("MeshUtilities");
	const bool bUseHighPrecisionWeights = true;

	{
		FRuntimeSkinWeightProfileData Profile;
		MeshUtilities.GenerateRuntimeSkinWeightData(&LODModel, SameWeights, bUseHighPrecisionWeights, Profile, &UnifiedBoneIndices);
		TestEqual(TEXT("Profile equal to the base weights has no overrides"), Profile.VertexIndexToInfluenceOffset.Num(), 0);
	}

	{
		// Vertex 3 (section 1, local bones 1, 0) becomes rigid on local bone 0: skeleton bone 9, unified bone 3.
		TArray<FRawSkinWeight> ChangedWeights = SameWeights;
		ChangedWeights[3].InfluenceBones[0] = 0;
		ChangedWeights[3].InfluenceWeights[0] = 65535;
		ChangedWeights[3].InfluenceBones[1] = 0;
		ChangedWeights[3].InfluenceWeights[1] = 0;

		FRuntimeSkinWeightProfileData Profile;
		MeshUtilities.GenerateRuntimeSkinWeightData(&LODModel, ChangedWeights, bUseHighPrecisionWeights, Profile, &UnifiedBoneIndices);

		TestEqual(TEXT("Changed profile overrides one vertex"), Profile.VertexIndexToInfluenceOffset.Num(), 1);

		const uint32* InfluenceOffset = Profile.VertexIndexToInfluenceOffset.Find(3);
		if (TestNotNull(TEXT("Changed profile overrides vertex 3"), InfluenceOffset))
		{
			const int32 FirstInfluence = static_cast<int32>(*InfluenceOffset * Profile.NumWeightsPerVertex);
			TestTrue(TEXT("Override has bone IDs"), Profile.BoneIDs.IsValidIndex(FirstInfluence));
			if (Profile.BoneIDs.IsValidIndex(FirstInfluence))
			{
				TestEqual(TEXT("Override bone ID is the unified index"), static_cast<int32>(Profile.BoneIDs[FirstInfluence]), 3);
			}
		}
	}

	return true;
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
