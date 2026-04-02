// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/FrameRate.h"
#include "Transcoder/TmvMediaTranscodeStage.h"
#include "TmvMediaFrameProducer.generated.h"

#define UE_API TMVMEDIA_API

struct FTmvMediaFrameMips;

/**
 * Track information for the currently playing tracks from the frame producer stage.
 */
USTRUCT()
struct FTmvMediaFrameProducerTrackInfo
{
	GENERATED_BODY()

	/** Track's frame rate. */
	UPROPERTY()
	FFrameRate FrameRate = FFrameRate(24, 1);

	/** Track's duration. */
	UPROPERTY()
	FTimespan Duration = FTimespan::Zero();
};

/**
 * Base class for producer stage of transcode pipeline.
 * @see UTmvMediaTranscodeJob
 */
UCLASS(MinimalAPI)
class UTmvMediaFrameProducer : public UTmvMediaTranscodeStage
{
	GENERATED_BODY()
public:
	// todo: Add Media Info Request API for UI purposes.

	/** Returns a copy of the current video track info. */
	UE_API FTmvMediaFrameProducerTrackInfo GetVideoTrackInfo() const;

	/** Set the video track info. */
	UE_API void SetVideoTrackInfo(const FTmvMediaFrameProducerTrackInfo& InVideoTrackInfo);

protected:
	/** Track Info critical section. */
	mutable FCriticalSection TrackInfoLock;

	/** Information about the currently playing video track. */
	FTmvMediaFrameProducerTrackInfo VideoTrackInfo;
};

#undef UE_API