// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/FrameTime.h"
#include "Misc/Optional.h"

class ISequencer;

namespace UE::TakeRecorder
{
/** A section of time where the engine fell behind and tried to catchup. */
struct FCatchupTimeRange
{
	/** The first frame at which the timecode started being behind */
	FFrameTime StartTime;
	/** The last frame at which the timecode was still behind */
	FFrameTime EndTime;

	/**
	 * The frame at which the timecode has caught up again.
	 * That's the frame immediately after EndTime.
	 *
	 * Unset if the recording ended with a frame at which timecode was behind.
	 */
	TOptional<FFrameTime> FirstOkFrame;
};

/** Data about a frame at which timecode was skipped */
struct FSkippedTimecodeMarker
{
	/** The frame at which the timecode did not match. */
	FFrameTime Frame;
};

/** All data required to draw */
struct FTimecodeHitchData
{
	/** Frames at which the timecode was skipped (previous frame was not current frame - 1). */
	TArray<FSkippedTimecodeMarker> SkippedTimecodeMarkers;

	/** Frames at which timecode was repeated (previous frame had the same timecode). */
	TArray<FSkippedTimecodeMarker> RepeatedTimecodeMarkers;

	/** Sections at which the engine fell behind timecode. */
	TArray<FCatchupTimeRange> CatchupTimes;

	void Reset()
	{
		SkippedTimecodeMarkers.Reset();
		CatchupTimes.Reset();
	}
};

/**
 * Tries to find the required tracks for analysing hitches, and then analyses them.
 * @return Analyzed hitch data if required tracks were found.
 */
TOptional<FTimecodeHitchData> AnalyseHitches(ISequencer& InSequencer);

/** @return Whether there is any hitch data that can be analyzed. */
bool HasHitchData(ISequencer& InSequencer);
}
