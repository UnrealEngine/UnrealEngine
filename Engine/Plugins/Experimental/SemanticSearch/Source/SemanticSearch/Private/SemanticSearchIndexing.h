// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "SearchCacheCollection.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HAL/CriticalSection.h"
#include "IO/IoHash.h"
#include "Templates/SharedPointer.h"

#include <atomic>

struct FARFilter;

namespace UE::SemanticSearch
{
	class FAssetVisibilityFilter;
}

namespace UE::SemanticSearch::Private
{
	FIoHash GetPackageSavedHash(FName PackageName);

	enum class EIndexingMode : uint8
	{
		All,
		Unindexed,
		RetryFailed
	};

	struct FIndexingRequest
	{
		EIndexingMode Mode = EIndexingMode::Unindexed;
		uint32 IndexId = 0;
		bool bSkipFailed = true;
		bool bBuildOnMiss = true;
		std::atomic<bool> bCancelled{false};
		TArray<FSearchCacheSessionPtr> ProjectSessions;
		TArray<FAssetData> Candidates;
		TArray<int64> CandidateIDs;
		TSet<int64> IndexedIDs;
		TSet<int64> FailedIDs;
		TArray<FAssetData> Assets;
		FGraphEventRef QueriesComplete = FGraphEvent::CreateGraphEvent();
		FGraphEventRef EnumerationComplete;
		FGraphEventRef PreparationComplete;
		int32 RemainingQueries = 0;
		FCriticalSection QueryLock;
		bool bQueriesComplete = false;

		bool CanSubmit(uint32 CurrentIndexId) const;
		void CompleteQueries();
		void Cancel();
		void OnQueryComplete(TSet<int64>&& IDs, bool bIndexed);
		void FilterSupportedCandidates(TConstArrayView<FString> IndexedPaths, const FAssetVisibilityFilter& Visibility);
		void FilterCandidates();
	};

	void StartPreparation(
		const TSharedRef<FIndexingRequest, ESPMode::ThreadSafe>& Request,
		FARFilter SupportedFilter,
		TArray<FString> IndexedPaths,
		TSharedRef<const FAssetVisibilityFilter> Visibility);
}
