// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioModulationInsightsQueryTypes.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

#define UE_API AUDIOMODULATIONINSIGHTS_API

// Modulator and modulation destination query logic over plain data, shared by their providers and the tests.
namespace AudioModulationInsights::Queries
{
	// Applies the modulator filter on top of MatchesFilter: ModulatorTypes and ModulatorIds are exact matches.
	UE_API bool MatchesModulatorFilter(const FAudioModulationInsightsModulatorFilter& InFilter, const FString& InAssetPath, const FString& InDisplayName, const int64 InModulatorId, const EAudioModulationInsightsModulatorType InModulatorType);

	// Applies the destination filter on top of MatchesFilter, which reads the owner path and display name: DestinationNames and DestinationIds are exact matches.
	UE_API bool MatchesDestinationFilter(const FAudioModulationInsightsDestinationFilter& InFilter, const FString& InOwnerPath, const FString& InOwnerDisplayName, const FString& InDestinationName, const int64 InDestinationId);

	// Display name of a destination history series, which tells apart the destinations of one owner.
	UE_API FString MakeDestinationSeriesDisplayName(const FString& InOwnerDisplayName, const FString& InDestinationName);
} // namespace AudioModulationInsights::Queries

#undef UE_API
