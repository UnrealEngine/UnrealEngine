// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Misc/FrameRate.h"
#include "Transcoder/TmvMediaFrameProducer.h"

#include "TmvMediaFileSequenceFrameProducer.generated.h"

class IImageWrapperModule;

/**
 * Transcoding Frame Producer Stage implementation for image file sequence using ImageCore.
 */
UCLASS(MinimalAPI)
class UTmvMediaFileSequenceFrameProducer : public UTmvMediaFrameProducer
{
	GENERATED_BODY()
public:
	UTmvMediaFileSequenceFrameProducer();
	
	//~ Begin UTmvMediaTranscodeStage
	virtual bool Start(UTmvMediaTranscodeJob* InParentJob) override;
	virtual void RequestStop(UTmvMediaTranscodeJob* InParentJob) override;
	//~ End UTmvMediaTranscodeStage

	/** Frame rate the source states for the last run (frame rate override, or the image media player's default for non-EXR files); invalid if none. */
	FFrameRate GetSourceFrameRate() const
	{
		return SourceFrameRate;
	}

private:
	/** Main loop of the frame producer. */
	void ProcessAllImages(UTmvMediaTranscodeJob* InParentJob, const FString& InSequencePath);

	/**
	 * Process the frame InFrameNumber of a sequence starting at InFirstFrameIndex from the file InFilePaths[InFileIndex].
	 * With bInHoldMissingFrames, if that file cannot be read, the frame is read from the closest readable file before it,
	 * else after it.
	 */
	void ProcessFrame(UTmvMediaTranscodeJob* InParentJob, const TArray<FString>& InFilePaths, int32 InFileIndex,
		int32 InFrameNumber, int32 InFirstFrameIndex, bool bInHoldMissingFrames);

	/** Process one image, the frame InFrameNumber of a sequence starting at InFirstFrameIndex. */
	bool ProcessImage(UTmvMediaTranscodeJob* InParentJob, const FString& InImagePath, int32 InFrameNumber, int32 InFirstFrameIndex);

	/** Returns true if the job is cancelled. */
	bool IsCancelled(const UTmvMediaTranscodeJob* InParentJob) const;

	/** Number of frame being currently processed (in flight). */
	std::atomic<int32> NumActiveFrames = 0;

	/**
	 * Size in bytes of the first frame's decoded mip 0, recorded once by ProcessImage. Used to size
	 * the concurrency budget: the source resolution is only known after an image has been decoded.
	 */
	std::atomic<uint64> MeasuredMip0Bytes = 0;

	/** Frame rate of the input, resolved when the run starts. */
	FFrameRate InputFrameRate;

	/** Frame rate the source states (its frame rate override), resolved when the run starts; invalid if none. */
	FFrameRate SourceFrameRate;

	/** The image media player's default frame rate for image sequences, resolved when the run starts. */
	FFrameRate ImageSequenceDefaultFrameRate;

	/** The media source's Fill Gaps In Sequence setting (true without one), resolved when the run starts. */
	bool bFillGapsInSequence = true;

	/** Image format lookup, loaded when the run starts (on the main thread). */
	IImageWrapperModule* ImageWrapperModule = nullptr;

	/** Files of the current run that could not be read, reported when the run ends. Frame tasks add to it. */
	TSet<FString> UnreadableFiles;

	/** Guards UnreadableFiles. */
	FCriticalSection UnreadableFilesLock;
};