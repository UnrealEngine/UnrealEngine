// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchResult.h"
#include "Animation/BlendSpace.h"
#include "StructUtils/InstancedStruct.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchSchema.h"

namespace UE::PoseSearch
{

void FSearchResult::Update(float NewAssetTime)
{
	if (IsValid())
	{
		float RealTime = NewAssetTime;
		const FSearchIndexAsset& SearchIndexAsset = Database->GetSearchIndex().GetAssetForPose(PoseIdx);
		const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = Database->GetDatabaseAnimationAsset<FPoseSearchDatabaseAnimationAssetBase>(SearchIndexAsset);
		check(DatabaseAnimationAssetBase);
		if (const UBlendSpace* BlendSpace = Cast<UBlendSpace>(DatabaseAnimationAssetBase->GetAnimationAsset()))
		{
			TArray<FBlendSampleData> BlendSamples;
			int32 TriangulationIndex = 0;
			BlendSpace->GetSamplesFromBlendInput(SearchIndexAsset.GetBlendParameters(), BlendSamples, TriangulationIndex, true);
			const float PlayLength = BlendSpace->GetAnimationLengthFromSampleData(BlendSamples);

			// Asset player time for blendspaces is normalized [0, 1] so we need to convert 
			// to a real time before we advance it
			check(NewAssetTime >= 0.f && NewAssetTime <= 1.f);
			RealTime = NewAssetTime * PlayLength;
		}
		
		PoseIdx = Database->GetPoseIndexFromTime(RealTime, SearchIndexAsset);
		AssetTime = NewAssetTime;
	}
	else
	{
		Reset();
	}
}

const FSearchIndexAsset* FSearchResult::GetSearchIndexAsset(bool bMandatory) const
{
	if (bMandatory)
	{
		check(IsValid());
	}
	else if (!IsValid())
	{
		return nullptr;
	}

	return &Database->GetSearchIndex().GetAssetForPose(PoseIdx);
}

bool FSearchResult::CanAdvance(float DeltaTime) const
{
	const FSearchIndexAsset* SearchIndexAsset = GetSearchIndexAsset();
	if (!SearchIndexAsset)
	{
		return false;
	}
	
	if (SearchIndexAsset->IsLooping())
	{
		return true;
	}

	// leaving this if statement for debuggability
	if (INDEX_NONE != Database->GetPoseIndexFromTime(AssetTime + DeltaTime, *SearchIndexAsset))
	{
		return true;
	}

	return false;
}

} // namespace UE::PoseSearch
