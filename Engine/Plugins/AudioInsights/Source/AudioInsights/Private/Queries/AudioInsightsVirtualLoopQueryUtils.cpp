// Copyright Epic Games, Inc. All Rights Reserved.
#include "Queries/AudioInsightsVirtualLoopQueryUtils.h"

#include "Queries/AudioInsightsQueryUtils.h"

namespace UE::Audio::Insights::Queries
{
	bool MatchesVirtualLoopFilter(const FAudioInsightsVirtualLoopFilter& InFilter, const FString& InAssetPath, const FString& InDisplayName, const int64 InPlayOrderId)
	{
		const bool bMatchesPlayOrderId = InFilter.PlayOrderIds.IsEmpty() || InFilter.PlayOrderIds.Contains(InPlayOrderId);

		return bMatchesPlayOrderId && MatchesFilter(InFilter, InAssetPath, InDisplayName);
	}
} // namespace UE::Audio::Insights::Queries
