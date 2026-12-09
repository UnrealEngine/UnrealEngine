// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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

	bool MatchesDestinationFilter(const FAudioModulationInsightsDestinationFilter& InFilter, const FString& InOwnerPath, const FString& InOwnerDisplayName, const FString& InDestinationName, const int64 InDestinationId)
	{
		// FString comparison ignores case, so destination names match regardless of case
		const bool bMatchesDestinationName = InFilter.DestinationNames.IsEmpty() || InFilter.DestinationNames.Contains(InDestinationName);
		const bool bMatchesDestinationId   = InFilter.DestinationIds.IsEmpty()   || InFilter.DestinationIds.Contains(InDestinationId);

		return bMatchesDestinationName && bMatchesDestinationId && UE::Audio::Insights::Queries::MatchesFilter(InFilter, InOwnerPath, InOwnerDisplayName);
	}

	FString MakeDestinationSeriesDisplayName(const FString& InOwnerDisplayName, const FString& InDestinationName)
	{
		return FString::Printf(TEXT("%s (%s)"), *InOwnerDisplayName, *InDestinationName);
	}
} // namespace AudioModulationInsights::Queries
