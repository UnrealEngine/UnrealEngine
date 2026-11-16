// Copyright Epic Games, Inc. All Rights Reserved.
#include "HarmonixMetasound/Components/MusicTimer.h"
#include "HarmonixMetasound/Components/MusicTimerHandle.h"
#include "FrameBasedMusicMap.h"

DEFINE_LOG_CATEGORY(LogMusicTimer);

FMusicTimer::FMusicTimer(uint64 InUniqueIdentifier, const FMusicTimeInterval& InTimeInterval, const FMusicTimestamp& InStartTime, ECalibratedMusicTimebase InTimebase, bool InbLooping, FOnMusicalTimerExecuteNative InDelegate)
	: Timebase(InTimebase)
	, Delegate(InDelegate)
	, TimeInterval(InTimeInterval)
	, StartTime(InStartTime)
	, UniqueIdentifier(InUniqueIdentifier)
	, bLooping(InbLooping)
{
}

uint64 FMusicTimer::GetUniqueIdentifier() const
{
	return UniqueIdentifier;
}

void FMusicTimer::Reset()
{
	StartTime.Reset();
	PausedTime.Reset();
	UniqueIdentifier = 0;
	bLooping = false;
}

bool FMusicTimer::Update(const FMidiSongPos& SongPos)
{
	const FTimeSignature& TimeSignature = SongPos.TimeSignature;

	FMusicTimestamp EndTimestamp = StartTime;
	Harmonix::IncrementTimestampByInterval(EndTimestamp, TimeInterval, TimeSignature);

	FMusicTimestamp OffsetTimeStamp = EndTimestamp;
	Harmonix::IncrementTimestampByOffset(OffsetTimeStamp, TimeInterval, TimeSignature);

	if (SongPos.Timestamp >= OffsetTimeStamp)
	{
		// A copy, since the callback can stop the clock that owns SongPos.
		Delegate.ExecuteIfBound(FMidiSongPos(SongPos));
		if (IsLooping())
		{
			// Make sure the timer start position is old position + delay. Do not use current time as we may have overshot. 
			StartTime = EndTimestamp;
		}
		else
		{
			// We are done, remove timer.
			return true;
		}
	}

	return false;
}