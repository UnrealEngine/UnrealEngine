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
	Pause.Reset();
	UniqueIdentifier = 0;
	bLooping = false;
}

void FMusicTimer::SetPaused(bool bPause, const TOptional<FMidiSongPos>& SongPos)
{
	if (bPause == IsPaused())
	{
		return;
	}

	if (bPause)
	{
		Pause.Emplace();
		if (SongPos)
		{
			Pause->Timestamp = SongPos->Timestamp;
		}
		return;
	}

	if (SongPos && Pause->Timestamp)
	{
		// Whole bars move as bars, whatever their meter.
		StartTime.Bar += SongPos->Timestamp.Bar - Pause->Timestamp->Bar;
		StartTime.IncrementByBeats(SongPos->Timestamp.Beat - Pause->Timestamp->Beat, SongPos->TimeSignature);
	}
	Pause.Reset();
}

void FMusicTimer::UpdatePaused(const FMidiSongPos& SongPos)
{
	if (Pause && !Pause->Timestamp)
	{
		Pause->Timestamp = SongPos.Timestamp;
	}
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