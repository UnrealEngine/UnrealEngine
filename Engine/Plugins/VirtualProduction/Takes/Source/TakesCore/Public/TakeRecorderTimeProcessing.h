// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Misc/QualifiedFrameTime.h"
#include "Templates/Tuple.h"

class ULevelSequence;
class UMovieSceneTakeTrack;

namespace UE::TakesCore
{
/** Key: Recorded frame (to which to apply the timecode). Value: The timecode the recorded frame has. */
using FArrayOfRecordedTimePairs = TArray<TPair<FQualifiedFrameTime, FQualifiedFrameTime>>;

/** Creates a takes track to store timecode data on a take recorder source. */
TAKESCORE_API void ProcessRecordedTimes(
	ULevelSequence* InSequence, UMovieSceneTakeTrack* TakeTrack,
	const TOptional<TRange<FFrameNumber>>& FrameRange, const FArrayOfRecordedTimePairs& RecordedTimes
	);
}