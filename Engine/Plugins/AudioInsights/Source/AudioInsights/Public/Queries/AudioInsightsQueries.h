// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Queries/AudioInsightsQueryTypes.h"

#define UE_API AUDIOINSIGHTS_API

// Query functions over the data this module's providers hold. All timestamps are trace seconds. Game thread only.
// An empty result means nothing matched; these functions never raise or log for that.
namespace UE::Audio::Insights::Queries
{
	UE_API FAudioInsightsTimeInfo GetTimeInfo();

	// Audio Insights bookmarks with InStartTime <= Time <= InEndTime, oldest first.
	UE_API TArray<FAudioInsightsBookmark> FindBookmarks(const double InStartTime, const double InEndTime);
} // namespace UE::Audio::Insights::Queries

#undef UE_API
