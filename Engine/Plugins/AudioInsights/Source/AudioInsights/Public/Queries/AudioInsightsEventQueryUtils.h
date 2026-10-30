// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Queries/AudioInsightsQueryTypes.h"

#define UE_API AUDIOINSIGHTS_API

// Event Log query logic over plain data, shared by its provider and the tests.
namespace UE::Audio::Insights::Queries
{
	// Applies the event filter on top of MatchesFilter: EventNames, ActorLabels and PlayOrderIds are exact matches.
	UE_API bool MatchesAudioEventFilter(const FAudioInsightsAudioEventFilter& InFilter, const FString& InEventName, const FString& InAssetPath, const FString& InDisplayName, const FString& InActorLabel, const int64 InPlayOrderId);
} // namespace UE::Audio::Insights::Queries

#undef UE_API
