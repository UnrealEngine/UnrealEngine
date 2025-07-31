// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchResult.h"
#include "Animation/BlendSpace.h"
#include "Animation/AnimationAsset.h"
#include "PoseSearch/MultiAnimAsset.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchSchema.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PoseSearchResult)

namespace UE::PoseSearch
{

/////////////////////////////////////////////////////
// FDatabasePoseIdx

const FSearchIndexAsset* FDatabasePoseIdx::GetSearchIndexAsset(bool bMandatory) const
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

const UAnimationAsset* FDatabasePoseIdx::GetCurrentResultAnimationAsset() const
{
	if (const FSearchIndexAsset* SearchIndexAsset = GetSearchIndexAsset())
	{
		return Database->GetDatabaseAnimationAsset(*SearchIndexAsset)->GetAnimationAssetForRole(Database->Schema->GetDefaultRole());
	}
	return nullptr;
}

const UAnimationAsset* FDatabasePoseIdx::GetCurrentResultAnimationAsset(const FRole& Role) const
{
	if (const FSearchIndexAsset* SearchIndexAsset = GetSearchIndexAsset())
	{
		return Database->GetDatabaseAnimationAsset(*SearchIndexAsset)->GetAnimationAssetForRole(Role);
	}
	return nullptr;
}

/////////////////////////////////////////////////////
// FSearchResult

bool FSearchResult::DebugValidate() const
{
	bool bIsValidated = true;

#if WITH_EDITOR && ENABLE_ANIM_DEBUG

	if (IsValid())
	{
		const FSearchIndex& SearchIndex = Database->GetSearchIndex();
		const FSearchIndexAsset& SearchIndexAsset = SearchIndex.GetAssetForPose(PoseIdx);
		if (const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = Database->GetDatabaseAnimationAsset(SearchIndexAsset))
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			const float RealAssetTime = AssetTime * SearchIndexAsset.GetToRealTimeFactor();
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
			const int32 RecalculatedPoseIdx = SearchIndexAsset.GetPoseIndexFromTime(RealAssetTime, Database->Schema->SampleRate);
			if (RecalculatedPoseIdx != PoseIdx)
			{
				bIsValidated = false;
			}
		}
		else
		{
			bIsValidated = false;
		}
	}

#endif // WITH_EDITOR && ENABLE_ANIM_DEBUG

	return bIsValidated;
}

void FSearchResult::UpdateWithNormalizedTime(float NormalizedTime)
{
	check(DebugValidate());

	if (IsValid())
	{
		// for non blend spaces the real time corrisponds to the normalized time!
		const FSearchIndexAsset& SearchIndexAsset = Database->GetSearchIndex().GetAssetForPose(PoseIdx);
		const float RealTime = NormalizedTime * SearchIndexAsset.GetToRealTimeFactor();
		
#if WITH_EDITOR && DO_CHECK
		const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = Database->GetDatabaseAnimationAsset(SearchIndexAsset);
		check(DatabaseAnimationAssetBase);
		if (Cast<UBlendSpace>(DatabaseAnimationAssetBase->GetAnimationAssetForRole(Database->Schema->GetDefaultRole())))
		{
			const float PlayLength = DatabaseAnimationAssetBase->GetPlayLength(SearchIndexAsset.GetBlendParameters());
			if (PlayLength > UE_KINDA_SMALL_NUMBER)
			{
				// Asset player time for blendspaces is normalized [0, 1] so we need to convert 
				// to a real time before we advance it
				check(NormalizedTime >= 0.f && NormalizedTime <= 1.f);
				check(FMath::IsNearlyEqual(RealTime, NormalizedTime * PlayLength));
			}
			else
			{
				check(FMath::IsNearlyEqual(SearchIndexAsset.GetToRealTimeFactor(), 1.f));
			}
		}
		else
		{
			check(FMath::IsNearlyEqual(SearchIndexAsset.GetToRealTimeFactor(), 1.f));
		}
#endif // WITH_EDITOR && DO_CHECK
		
		PoseIdx = SearchIndexAsset.GetPoseIndexFromTime(RealTime, Database->Schema->SampleRate);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		AssetTime = NormalizedTime;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
	else
	{
		Reset();
	}
	
	check(DebugValidate());
}

void FSearchResult::UpdateWithRealTime(float RealTime)
{
	check(DebugValidate());

	if (IsValid())
	{
		const FSearchIndexAsset& SearchIndexAsset = Database->GetSearchIndex().GetAssetForPose(PoseIdx);
		check(SearchIndexAsset.GetToRealTimeFactor() > UE_KINDA_SMALL_NUMBER);
		const float NormalizedTime = RealTime / SearchIndexAsset.GetToRealTimeFactor();

#if WITH_EDITOR && DO_CHECK
		const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = Database->GetDatabaseAnimationAsset(SearchIndexAsset);
		check(DatabaseAnimationAssetBase);
		if (Cast<UBlendSpace>(DatabaseAnimationAssetBase->GetAnimationAssetForRole(Database->Schema->GetDefaultRole())))
		{
			const float PlayLength = DatabaseAnimationAssetBase->GetPlayLength(SearchIndexAsset.GetBlendParameters());
			if (PlayLength > UE_KINDA_SMALL_NUMBER)
			{
				// Asset player time for blendspaces is normalized [0, 1] so we need to convert 
				// to a real time before we advance it
				check(RealTime >= 0.f && RealTime <= PlayLength);
				check(FMath::IsNearlyEqual(NormalizedTime, PlayLength > UE_KINDA_SMALL_NUMBER ? RealTime / PlayLength : 0.f));
			}
			else
			{
				check(FMath::IsNearlyEqual(SearchIndexAsset.GetToRealTimeFactor(), 1.f));
			}
		}
		else
		{
			check(FMath::IsNearlyEqual(SearchIndexAsset.GetToRealTimeFactor(), 1.f));
		}
#endif // WITH_EDITOR && DO_CHECK

		PoseIdx = SearchIndexAsset.GetPoseIndexFromTime(RealTime, Database->Schema->SampleRate);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		AssetTime = NormalizedTime;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
	else
	{
		Reset();
	}
	
	check(DebugValidate());
}

bool FSearchResult::IsEventSearchFromTag(const FGameplayTag& EventTag) const
{
	check(IsValid());
	return Database->GetSearchIndex().EventData.IsPoseFromEventTag(EventPoseIdx, EventTag);
}

float FSearchResult::CalculateTimeToEvent() const
{
	check(IsValid() && IsEventSearchResult());
	const FSearchIndex& SearchIndex = Database->GetSearchIndex();

	check(SearchIndex.PoseMetadata[PoseIdx].GetAssetIndex() == SearchIndex.PoseMetadata[EventPoseIdx].GetAssetIndex());
	const FSearchIndexAsset& SearchIndexAsset = SearchIndex.GetAssetForPose(PoseIdx);

	// @todo: the mathc here can be simplified between GetDeltaTimeBetweenPoseIndexes and GetTimeFromPoseIndex methods
	// DeltaTimeBetweenPoseAndEvent is the time in seconds between the event pose (EventPoseIdx) and the current pose (PoseIdx) taking into consideration looping.
	const float DeltaTimeBetweenPoseAndEvent = SearchIndexAsset.GetDeltaTimeBetweenPoseIndexes(PoseIdx, EventPoseIdx, Database->Schema->SampleRate);
	// PoseQuantizedTime is the quantized time associated to PoseIdx
	const float PoseQuantizedTime = SearchIndexAsset.GetTimeFromPoseIndex(PoseIdx, Database->Schema->SampleRate);
	// AssetTime is the current search result time, that differs from PoseQuantizedTime in case this search result is from a continuing pose search
	// we calculate the QuantizationError as differnece between AssetTime and PoseQuantizedTime, time in seconds that this search result drifted away from the quantized time of the associated PoseIdx
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const float QuantizationError = AssetTime - PoseQuantizedTime;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	// time to event can be negative if PoseIdx already passed EventPoseIdx and the asset is not looping
	const float TimeToEvent = DeltaTimeBetweenPoseAndEvent - QuantizationError;
	return TimeToEvent;
}

void FSearchResult::InitFrom(const FPoseSearchBlueprintResult& BlueprintResult)
{
	PoseCost = FPoseSearchCost(BlueprintResult.SearchCost, 0.f, 0.f, 0.f);
	PoseIdx = BlueprintResult.SelectedDatabase ? BlueprintResult.SelectedDatabase->GetPoseIndex(BlueprintResult.SelectedAnim.Get(), BlueprintResult.SelectedTime, BlueprintResult.bIsMirrored, BlueprintResult.BlendParameters) : INDEX_NONE;
	EventPoseIdx = INDEX_NONE;
	Database = BlueprintResult.SelectedDatabase;
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	AssetTime = BlueprintResult.SelectedTime;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	bIsContinuingPoseSearch = BlueprintResult.bIsContinuingPoseSearch;

#if WITH_EDITOR && ENABLE_ANIM_DEBUG && UE_POSE_SEARCH_TRACE_ENABLED
	BruteForcePoseCost = FPoseSearchCost();
	BestPosePos = 0;
#endif // WITH_EDITOR && ENABLE_ANIM_DEBUG && UE_POSE_SEARCH_TRACE_ENABLED
}

/////////////////////////////////////////////////////
// FSearchResults_Single
void FSearchResults_Single::UpdateWith(const FSearchResult& SearchResult)
{
	check(SearchResult.IsValid());
	if (SearchResult.PoseCost < SingleSearchResult.PoseCost)
	{
		SingleSearchResult = SearchResult;
	}
}

void FSearchResults_Single::FinalizeResults()
{
	if (SingleSearchResult.IsValid() && !SingleSearchResult.IsAssetTimeValid())
	{
		SingleSearchResult.SetAssetTime(SingleSearchResult.Database->GetNormalizedAssetTime(SingleSearchResult.PoseIdx));
		check(SingleSearchResult.DebugValidate());
	}
}

FSearchResult FSearchResults_Single::GetBestResult() const
{
	return SingleSearchResult;
}

bool FSearchResults_Single::ShouldPerformSearch(float SearchMinimumCost) const
{
	return SingleSearchResult.PoseCost > SearchMinimumCost;
}

bool FSearchResults_Single::IterateOverSearchResults(const TFunctionRef<bool(const FSearchResult& SearchResult)> IterateOverSearchResultsFunction) const
{
	return IterateOverSearchResultsFunction(SingleSearchResult);
}

/////////////////////////////////////////////////////
// FSearchResults_Multi
FSearchResults_Multi::FSearchResults_Multi(int32 InMaxNumberOfWantedResults)
	: MaxNumberOfWantedResults(InMaxNumberOfWantedResults)
{
	check(MaxNumberOfWantedResults > 0); // or else we need to refine the logic in UpdateWith
	SearchResults.Reserve(MaxNumberOfWantedResults);
}

void FSearchResults_Multi::UpdateWith(const FSearchResult& SearchResult)
{
	check(SearchResult.IsValid());
	if (SearchResults.Num() < MaxNumberOfWantedResults)
	{
		SearchResults.Add(SearchResult);

		// @todo: speed up this sort, since SearchResults started alreay sorted!
		SearchResults.Sort([](const FSearchResult& A, const FSearchResult& B)
			{
				return A.PoseCost < B.PoseCost;
			});
	}
	else
	{
		FSearchResult& WorstResult = SearchResults.Last();
		if (SearchResult.PoseCost < WorstResult.PoseCost)
		{
			WorstResult = SearchResult;

			// @todo: speed up this sort, since SearchResults started alreay sorted!
			SearchResults.Sort([](const FSearchResult& A, const FSearchResult& B)
				{
					return A.PoseCost < B.PoseCost;
				});
		}
	}
}

void FSearchResults_Multi::FinalizeResults()
{
	for (FSearchResult& SearchResult : SearchResults)
	{
		check(SearchResult.IsValid());
		if (!SearchResult.IsAssetTimeValid())
		{
			SearchResult.SetAssetTime(SearchResult.Database->GetNormalizedAssetTime(SearchResult.PoseIdx));
			check(SearchResult.DebugValidate());
		}
	}
}

FSearchResult FSearchResults_Multi::GetBestResult() const
{
	if (!SearchResults.IsEmpty())
	{
		return SearchResults[0];
	}
	return FSearchResult();
}

bool FSearchResults_Multi::ShouldPerformSearch(float SearchMinimumCost) const
{
	if (SearchResults.IsEmpty())
	{
		return true;
	}

	return SearchResults.Last().PoseCost > SearchMinimumCost;
}

bool FSearchResults_Multi::IterateOverSearchResults(const TFunctionRef<bool(const FSearchResult& SearchResult)> IterateOverSearchResultsFunction) const
{
	for (const FSearchResult& SearchResult : SearchResults)
	{
		if (IterateOverSearchResultsFunction(SearchResult))
		{
			return true;
		}
	}
	return false;
}

/////////////////////////////////////////////////////
// FSearchResults_AssetBests
void FSearchResults_AssetBests::UpdateWith(const FSearchResult& SearchResult)
{
	check(SearchResult.IsValid());
	if (const FSearchIndexAsset* SearchIndexAsset = SearchResult.GetSearchIndexAsset())
	{
		FSearchResult& BestSearchResultForSourceAssetIdx = SourceAssetIdxToBestSearchResult.FindOrAdd(SearchIndexAsset->GetSourceAssetIdx());
		if (SearchResult.PoseCost < BestSearchResultForSourceAssetIdx.PoseCost)
		{
			BestSearchResultForSourceAssetIdx = SearchResult;
		}
	}
}

void FSearchResults_AssetBests::FinalizeResults()
{
	for (TPair<int32, FSearchResult>& SourceAssetIdxToBestSearchResultPair : SourceAssetIdxToBestSearchResult)
	{
		FSearchResult& BestSearchResultForSourceAssetIdx = SourceAssetIdxToBestSearchResultPair.Value;
		check(BestSearchResultForSourceAssetIdx.IsValid());
		if (!BestSearchResultForSourceAssetIdx.IsAssetTimeValid())
		{
			BestSearchResultForSourceAssetIdx.SetAssetTime(BestSearchResultForSourceAssetIdx.Database->GetNormalizedAssetTime(BestSearchResultForSourceAssetIdx.PoseIdx));
			check(BestSearchResultForSourceAssetIdx.DebugValidate());
		}
	}
}

FSearchResult FSearchResults_AssetBests::GetBestResult() const
{
	FSearchResult BestSearchResult;
	for (const TPair<int32, FSearchResult>& SourceAssetIdxToBestSearchResultPair : SourceAssetIdxToBestSearchResult)
	{
		const FSearchResult& BestSearchResultForSourceAssetIdx = SourceAssetIdxToBestSearchResultPair.Value;
		if (BestSearchResultForSourceAssetIdx.PoseCost < BestSearchResult.PoseCost)
		{
			BestSearchResult = BestSearchResultForSourceAssetIdx;
		}
	}
	return BestSearchResult;
}

bool FSearchResults_AssetBests::ShouldPerformSearch(float SearchMinimumCost) const
{
	return true;
}

bool FSearchResults_AssetBests::IterateOverSearchResults(const TFunctionRef<bool(const FSearchResult& SearchResult)> IterateOverSearchResultsFunction) const
{
	for (const TPair<int32, FSearchResult>& SourceAssetIdxToBestSearchResultPair : SourceAssetIdxToBestSearchResult)
	{
		if (IterateOverSearchResultsFunction(SourceAssetIdxToBestSearchResultPair.Value))
		{
			return true;
		}
	}
	return false;
}

} // namespace UE::PoseSearch

bool FPoseSearchBlueprintResult::InitFrom(const UE::PoseSearch::FSearchResult& SearchResult, float InWantedPlayRate)
{
	using namespace UE::PoseSearch;

	if (const FSearchIndexAsset* SearchIndexAsset = SearchResult.GetSearchIndexAsset())
	{
		const UPoseSearchDatabase* Database = SearchResult.Database.Get();

		const FPoseSearchDatabaseAnimationAssetBase* DatabaseAsset = Database->GetDatabaseAnimationAsset(*SearchIndexAsset);
		check(DatabaseAsset);
		
#if WITH_EDITORONLY_DATA
		SelectedAnimation_DEPRECATED = DatabaseAsset->GetAnimationAsset();
#endif // WITH_EDITORONLY_DATA

		SelectedAnim = DatabaseAsset->GetAnimationAsset();
		SelectedTime = SearchResult.GetAssetTime();
		bIsContinuingPoseSearch = SearchResult.bIsContinuingPoseSearch;
		WantedPlayRate = InWantedPlayRate;
		bLoop = SearchIndexAsset->IsLooping();
		bIsMirrored = SearchIndexAsset->IsMirrored();
		BlendParameters = SearchIndexAsset->GetBlendParameters();
		SelectedDatabase = Database;
		SearchCost = SearchResult.PoseCost;
		Role = Database->Schema->GetDefaultRole();

		bIsInteraction = false;
		ActorRootTransforms.Reset();
		ActorRootBoneTransforms.Reset();
		AnimContexts.Reset();
		return true;
	}
	
	*this = FPoseSearchBlueprintResult();
	return false;
}

UAnimationAsset* FPoseSearchBlueprintResult::GetAnimationAssetForRole()
{
	if (UAnimationAsset* AnimationAsset = Cast<UAnimationAsset>(SelectedAnim))
	{
		return AnimationAsset;
	}
	
	if (UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(SelectedAnim))
	{
		return MultiAnimAsset->GetAnimationAsset(Role);
	}

	return nullptr;
}

bool FPoseSearchBlueprintResult::operator==(const FPoseSearchBlueprintResult& Other) const
{
	return	
#if WITH_EDITORONLY_DATA
		SelectedAnimation_DEPRECATED == Other.SelectedAnimation_DEPRECATED &&
#endif // WITH_EDITORONLY_DATA
		SelectedAnim == Other.SelectedAnim &&
		SelectedTime == Other.SelectedTime &&
		bIsContinuingPoseSearch == Other.bIsContinuingPoseSearch &&
		WantedPlayRate == Other.WantedPlayRate &&
		bLoop == Other.bLoop &&
		bIsMirrored == Other.bIsMirrored &&
		BlendParameters == Other.BlendParameters &&
		SelectedDatabase == Other.SelectedDatabase &&
		SearchCost == Other.SearchCost &&
		bIsInteraction == Other.bIsInteraction &&
		Role == Other.Role &&
		AnimContexts == Other.AnimContexts &&

		// FTransform(s) don't have operator == so we need to do do some custom work here :/
		ActorRootTransforms.Num() == Other.ActorRootTransforms.Num() &&
		ActorRootBoneTransforms.Num() == Other.ActorRootBoneTransforms.Num() &&
		FMemory::Memcmp(ActorRootTransforms.GetData(), Other.ActorRootTransforms.GetData(), sizeof(FTransform) * ActorRootTransforms.Num()) == 0 &&
		FMemory::Memcmp(ActorRootBoneTransforms.GetData(), Other.ActorRootBoneTransforms.GetData(), sizeof(FTransform) * ActorRootBoneTransforms.Num()) == 0;
}