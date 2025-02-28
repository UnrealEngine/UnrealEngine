// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Delegates/Delegate.h"

#include "SubtitlesAndClosedCaptionsDelegates.generated.h"

class FCanvas;
class UAssetUserData;

UENUM()
enum class ESubtitleTiming : uint8
{
	InternallyTimed,
	ExternallyTimed
};


struct ENGINE_API FQueueSubtitleParameters
{
	const UAssetUserData& Subtitle;
	TOptional<float> Duration;
};

class ENGINE_API FSubtitlesAndClosedCaptionsDelegates
{
public:

	// Have the subtitle subsystem to queue a subtitle to be displayed
	static TDelegate<void(const FQueueSubtitleParameters&, const ESubtitleTiming)> QueueSubtitle;

	static TDelegate<bool(const UAssetUserData&)> IsSubtitleActive;

	static TDelegate<void(const UAssetUserData&)> StopSubtitle;

	static TDelegate<void()> StopAllSubtitles;

	// Have the subtitle subsystem to display the highest priority subtitle. DisplaySubtitles is expected to be called/drawn per frame.
	static TDelegate<void(FCanvas&)> DisplaySubtitle;
};
