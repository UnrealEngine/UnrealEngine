// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/MusicalTime.h"
#include "Harmonix/MusicalTimebase.h"
#include "HarmonixMetasound/DataTypes/MusicTimeInterval.h"
#include "HarmonixMidi/MidiSongPos.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMusicTimer, Warning, All);

/** Called with the song position the timer fired at. */
DECLARE_DELEGATE_OneParam(FOnMusicalTimerExecuteNative, const FMidiSongPos& /*SongPos*/);

#define UE_API HARMONIXMETASOUND_API

class FMusicTimer
{
public:
	friend class UMusicTimerManager;
	friend class UMusicClock;
	UE_API FMusicTimer(uint64 InUniqueIdentifier, const FMusicTimeInterval& InTimeInterval, const FMusicTimestamp& InStartTime, ECalibratedMusicTimebase InTimebase, bool InbLooping, FOnMusicalTimerExecuteNative InDelegate);

	ECalibratedMusicTimebase GetTimebase() const { return Timebase; }
	uint64 GetUniqueIdentifier() const;

	bool IsLooping() const { return bLooping; }
	bool IsPaused() const { return PausedTime.IsSet(); }

	// Returns whether or not the timer is finished
	bool Update(const FMidiSongPos& SongPos);
	void Reset();
private:

	UPROPERTY(EditAnywhere, Category = "Music|Timer")
	ECalibratedMusicTimebase Timebase = ECalibratedMusicTimebase::VideoRenderTime;

	FOnMusicalTimerExecuteNative Delegate;
	FMusicTimeInterval TimeInterval;
	FMusicTimestamp StartTime;
	TOptional<FMusicTimestamp> PausedTime;
	uint64 UniqueIdentifier = 0;
	bool bLooping = false;
};

#undef UE_API