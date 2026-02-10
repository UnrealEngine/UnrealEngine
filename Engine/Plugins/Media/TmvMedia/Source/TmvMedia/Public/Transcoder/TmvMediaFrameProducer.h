// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Transcoder/TmvMediaTranscodeStage.h"
#include "TmvMediaFrameProducer.generated.h"

#define UE_API TMVMEDIA_API

struct FTmvMediaFrameMips;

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
};

#undef UE_API