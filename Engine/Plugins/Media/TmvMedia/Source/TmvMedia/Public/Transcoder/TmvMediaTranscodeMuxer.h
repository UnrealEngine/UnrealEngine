// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/CriticalSection.h"
#include "Transcoder/TmvMediaTranscodeStage.h"

#include "TmvMediaTranscodeMuxer.generated.h"

#define UE_API TMVMEDIA_API

struct FTmvMediaFrameTimeInfo;

/**
 * Base class for muxer stage of transcode pipeline.
 * @see UTmvMediaTranscodeJob
 */
UCLASS(MinimalAPI)
class UTmvMediaTranscodeMuxer : public UTmvMediaTranscodeStage
{
	GENERATED_BODY()
public:
	/**
	 * Opens a stream.
	 * 
	 * @param InParentJob Parent Job this stage is part of.
	 * @param InStreamName Name given to the stream (will be used for filename prefix in case of file sequence muxer).
	 * @param InExtension Extension for the filename in case of file sequence muxer.
	 * @return Index of the stream or INDEX_NONE in case of error.
	 * 
	 * todo: api only for file sequence muxer. Will be revisited for containers.
	 */
	UE_API virtual int32 OpenStream(UTmvMediaTranscodeJob* InParentJob, const FString& InStreamName, const FString& InExtension);

	/**
	 * Push an access unit buffer in the stream at the given index (must call OpenStream first). 
	 */
	UE_API virtual void ReceiveAccessUnit(
		UTmvMediaTranscodeJob* InParentJob,
		int32 InStreamId,
		const FTmvMediaFrameTimeInfo& TimeInfo,
		TSharedPtr<TArray64<uint8>>&& InAccessUnit); // todo: improve abstraction to bridge different implementations.

protected:
	/** Stream information */
	struct FStreamInfo
	{
		FString StreamName;
		FString Extension;
	};
	
	/** Array of currently opened streams. */
	TArray<FStreamInfo> Streams;

	/** Critical section for the stream array. */
	FCriticalSection StreamsCS;
};

#undef UE_API