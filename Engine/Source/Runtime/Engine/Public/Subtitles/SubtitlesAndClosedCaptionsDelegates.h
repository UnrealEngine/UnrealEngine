// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Delegates/Delegate.h"

#include "SubtitlesAndClosedCaptionsDelegates.generated.h"

#define UE_API ENGINE_API

class FCanvas;
class UAssetUserData;

// Externally-Timed subtitles must be manually added and removed with USubtitlesSubsystem::QueueSubtitle and ::StopSubtitle.
// For the initial delay before becoming visible, use USubtitleAssetUserData::StartOffset instead of this enum.
UENUM()
enum class ESubtitleTiming : uint8
{
	InternallyTimed,
	ExternallyTimed
};


struct FQueueSubtitleParameters
{
	const UAssetUserData& Subtitle;
	TOptional<float> Duration;
};

class FSubtitlesAndClosedCaptionsDelegates
{
public:

	// Have the subtitle subsystem to queue a subtitle to be displayed
	static UE_API TDelegate<void(const FQueueSubtitleParameters&, const ESubtitleTiming)> QueueSubtitle;

	static UE_API TDelegate<bool(const UAssetUserData&)> IsSubtitleActive;

	static UE_API TDelegate<void(const UAssetUserData&)> StopSubtitle;

	static UE_API TDelegate<void()> StopAllSubtitles;
};

#undef UE_API
