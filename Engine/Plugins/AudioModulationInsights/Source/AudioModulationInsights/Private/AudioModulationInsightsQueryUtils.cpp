// Copyright Epic Games, Inc. All Rights Reserved.
#include "AudioModulationInsightsQueryUtils.h"

#include "Queries/AudioInsightsQueryUtils.h"

namespace AudioModulationInsights::Queries
{
	bool MatchesModulatorFilter(const FAudioModulationInsightsModulatorFilter& InFilter, const FString& InAssetPath, const FString& InDisplayName, const int64 InModulatorId, const EAudioModulationInsightsModulatorType InModulatorType)
	{
		const bool bMatchesModulatorType = InFilter.ModulatorTypes.IsEmpty() || InFilter.ModulatorTypes.Contains(InModulatorType);
		const bool bMatchesModulatorId   = InFilter.ModulatorIds.IsEmpty()   || InFilter.ModulatorIds.Contains(InModulatorId);

		return bMatchesModulatorType && bMatchesModulatorId && UE::Audio::Insights::Queries::MatchesFilter(InFilter, InAssetPath, InDisplayName);
	}
} // namespace AudioModulationInsights::Queries
