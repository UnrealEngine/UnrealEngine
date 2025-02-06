// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PoseSearch/PoseSearchCost.h"
#include "PoseSearch/PoseSearchDefines.h"
#include "PoseSearchResult.generated.h"

class UPoseSearchDatabase;
class UPoseSearchSchema;
struct FGameplayTag;

namespace UE::PoseSearch
{
struct FSearchIndexAsset;

struct FSearchResult
{
	// best cost of the currently selected PoseIdx (it could be equal to ContinuingPoseCost)
	FPoseSearchCost PoseCost;
	
	// pose index from Database associated to this search result
	int32 PoseIdx = INDEX_NONE;

	// Experimental, this feature might be removed without warning, not for production use
	// if this search result is from an event search, EventPoseIdx is the pose index at event time from Database associated to this search result
	// if it's not an event search result EventPoseIdx is INDEX_NONE
	int32 EventPoseIdx = INDEX_NONE;

	// database associated to this search result. Poses are derived data stored in Database->GetSearchIndex()
	TWeakObjectPtr<const UPoseSearchDatabase> Database;

	// time of the associated GetSearchIndexAsset from this search. During continuing pose searches,
	// AssetTime is integrated by DeltaSeconds, so it's not precisely the quantized time associated to PoseIdx
	float AssetTime = 0.f;

	// true if the search result is from a continuing pose search
	bool bIsContinuingPoseSearch = false;

#if WITH_EDITOR && ENABLE_ANIM_DEBUG && UE_POSE_SEARCH_TRACE_ENABLED
	// debug information related to the brute force search, to be able to compare it versus a kdtree/vptree search
	FPoseSearchCost BruteForcePoseCost;
	int32 BestPosePos = 0;
#endif // WITH_EDITOR && ENABLE_ANIM_DEBUG && UE_POSE_SEARCH_TRACE_ENABLED

	// Attempts to set the internal state to match the provided asset time including updating the internal DbPoseIdx. 
	// If the provided asset time is out of bounds for the currently playing asset then this function will reset the 
	// state back to the default state.
	void Update(float NewAssetTime);

	bool IsValid() const
	{
		return
			PoseIdx != INDEX_NONE &&
			Database != nullptr;
	}

	// Experimental, this feature might be removed without warning, not for production use
	bool IsEventSearchResult() const
	{
		return EventPoseIdx != INDEX_NONE;
	}

	// Experimental, this feature might be removed without warning, not for production use
	// returns true if EventPoseIdx is from the input EventTag
	bool IsEventSearchFromTag(const FGameplayTag& EventTag) const;
	
	// Experimental, this feature might be removed without warning, not for production use
	float CalculateTimeToEvent() const;

	void Reset()
	{
		PoseIdx = INDEX_NONE;
		EventPoseIdx = INDEX_NONE;
		Database = nullptr;
		AssetTime = 0.0f;
		bIsContinuingPoseSearch = false;
	}

	POSESEARCH_API const FSearchIndexAsset* GetSearchIndexAsset(bool bMandatory = false) const;
	
	bool CanAdvance(float DeltaTime) const;

	bool operator==(const FSearchResult& Other) const
	{
		// best cost of the currently selected PoseIdx (it could be equal to ContinuingPoseCost)
		return 
			PoseCost == Other.PoseCost &&
			PoseIdx == Other.PoseIdx &&
			EventPoseIdx == Other.EventPoseIdx &&
			Database == Other.Database &&
			AssetTime == Other.AssetTime &&
			bIsContinuingPoseSearch == Other.bIsContinuingPoseSearch;
	}

	// Experimental, this feature might be removed without warning, not for production use
	static const FSearchResult DefaultSearchResult;
};

} // namespace UE::PoseSearch

USTRUCT(BlueprintType, Category="Animation|Pose Search")
struct POSESEARCH_API FPoseSearchBlueprintResult
{
	GENERATED_BODY()
public:

	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	TObjectPtr<const UObject> SelectedAnimation = nullptr;
	
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	float SelectedTime = 0.f;
	
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	bool bIsContinuingPoseSearch = false;
	
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	float WantedPlayRate = 0.f;

	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	bool bLoop = false;
	
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	bool bIsMirrored = false;
	
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	FVector BlendParameters = FVector::ZeroVector;

	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	TWeakObjectPtr<const UPoseSearchDatabase> SelectedDatabase = nullptr;

	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	float SearchCost = MAX_flt;
};

