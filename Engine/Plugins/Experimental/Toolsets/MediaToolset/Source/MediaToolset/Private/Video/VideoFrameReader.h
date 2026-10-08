// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

struct FImage;
struct IMFSample;

namespace UE::MediaToolset::Private
{
	/** Whether Dimensions rows of BGRA, walked from RowOffset at a signed Pitch, stay inside BufferBytes. */
	bool IsFrameBufferRangeValid(uint64 BufferBytes, uint64 RowOffset, int32 Pitch, FIntPoint Dimensions);

#if MEDIATOOLSET_WITH_MEDIA_FOUNDATION
	/**
	 * Whether every Media Foundation module this reader delay-loads is present, naming the first
	 * missing one in OutError. A call into a missing delay-loaded module raises a structured
	 * exception instead of returning a failure, so anything reaching Media Foundation has to ask
	 * before its first call rather than checking the result of one.
	 */
	bool IsMediaFoundationInstalled(FString& OutError);
#endif

/** Properties of a video file, as reported by its container. */
struct FVideoFileInfo
{
	double DurationSeconds = 0.0;
	FIntPoint Dimensions = FIntPoint::ZeroValue;
	double FrameRate = 0.0;
	int64 FrameCount = 0;
	bool bHasAudio = false;
	FString VideoCodec;
};

/**
 * Decodes frames from a video file at requested timestamps.
 *
 * Timestamp-addressed rather than index-addressed on purpose: screen recordings
 * are frequently variable-frame-rate, which makes a frame index meaningless
 * while a time remains exact.
 */
class IVideoFrameReader
{
public:
	virtual ~IVideoFrameReader() = default;

	/** Opens the file and reads its properties. Returns false and sets OutError on failure. */
	virtual bool Open(const FString& FilesystemPath, FString& OutError) = 0;

	virtual const FVideoFileInfo& GetInfo() const = 0;

	/**
	 * Decodes the frame whose presentation interval covers InTimeSeconds into OutImage as
	 * BGRA8, never merely the nearest frame decoded on the way there. Times on both sides are
	 * the file's presentation timeline, so an edit-list offset is corrected for here rather
	 * than by callers.
	 *
	 * OutActualTimeSeconds receives that frame's own time, at or before the request by up to
	 * one frame interval, and callers must report it in place of the request: a file whose
	 * leading frames prime the decoder answers an early request with a later frame instead.
	 *
	 * Out-of-range times clamp into the declared duration, so a container declaring none fails
	 * such a request rather than approximating it.
	 *
	 * ShouldAbort is polled between decoded samples, not merely between requested frames: a single
	 * seek can walk thousands of samples, so a coarser check would leave a caller waiting on work
	 * it has already abandoned. Returning true makes this call fail with an error naming the
	 * abort; it does not produce a partial frame.
	 */
	virtual bool ReadFrameAt(double InTimeSeconds, FImage& OutImage,
		double& OutActualTimeSeconds, TFunctionRef<bool()> ShouldAbort, FString& OutError) = 0;

	/** Creates a reader for this platform, or nullptr where none exists. */
	[[nodiscard]] static TUniquePtr<IVideoFrameReader> Create();
};

#if MEDIATOOLSET_WITH_MEDIA_FOUNDATION && WITH_DEV_AUTOMATION_TESTS
bool CopyVideoSampleForTesting(
	IMFSample& Sample,
	FIntPoint Dimensions,
	int32 Stride,
	FImage& OutImage,
	FString& OutError);
#endif

}
