// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "HarmonixMetasound/Components/MusicClockComponent.h"
#include "HarmonixMetasound/Components/MusicClockTypes.h"
#include "Harmonix/MusicalTimebase.h"
#include "HarmonixMidi/MidiSongPos.h"
#include "HarmonixMidi/SongMaps.h"
#include "Misc/Optional.h"

struct FMusicClockSettingsBase;
struct ISongMapEvaluator;

#define UE_API HARMONIXMETASOUND_API

class FMusicClockDriverBase : public TSharedFromThis<FMusicClockDriverBase>
{
public:
	UE_API FMusicClockDriverBase(UObject* WorldContextObject, const FMusicClockSettingsBase& Settings);
	UE_API virtual ~FMusicClockDriverBase();

	virtual TOptional<FVector> TryGetAudioSourceLocation() const = 0;

	UE_API void UpdateClockForGameFrame();

	// Maps a raw FPlatformTime::Seconds() value, plus OffsetSeconds, to song seconds on the clock's own ticks.
	// Anchor-aware overrides interpolate between anchors; unset here, and until the first anchor.
	virtual TOptional<double> GetSongTimeAtPlatformTime(double PlatformTimeSeconds, double OffsetSeconds = 0.0) const
	{
		return {};
	}

	UE_API double GetWallClockTime() const;

	EMusicClockState GetState() const { return MusicClockState; }
	// Unset until the timebase has a position.
	UE_API const TOptional<FMidiSongPos>& TryGetCurrentSongPos(ECalibratedMusicTimebase Timebase) const;
	UE_API const TOptional<FMidiSongPos>& TryGetPreviousSongPos(ECalibratedMusicTimebase Timebase) const;
	// Returns 0 until the timebase has two positions, and while not running.
	UE_API float GetDeltaBarF(ECalibratedMusicTimebase Timebase) const;
	UE_API float GetDeltaBeatF(ECalibratedMusicTimebase Timebase) const;

	UE_API void Start();
	UE_API void Pause();
	UE_API void Continue();
	UE_API void Stop();
	
	// A driver without song maps of its own answers with its DefaultMaps.
	virtual const ISongMapEvaluator& GetCurrentSongMapEvaluator() const = 0;

	virtual bool LoopedThisFrame(ECalibratedMusicTimebase Timebase) const = 0;
	virtual bool SeekedThisFrame(ECalibratedMusicTimebase Timebase) const = 0;

	virtual void Disconnect() = 0;

	// Musical beats and bars per real second, scaled by the clock advance rate. The song position's tempo isn't.
	// Returns 0 without a position.
	UE_API float GetCurrentBeatsPerSecond(ECalibratedMusicTimebase Timebase) const;
	UE_API float GetCurrentBarsPerSecond(ECalibratedMusicTimebase Timebase) const;

#if !UE_BUILD_SHIPPING
	// Short user readable description good for logging. Should include name of song or sound source or whatnot. 
	virtual FString GetDisplayName() const = 0;
#endif

	FSongMaps DefaultMaps;
	
	float CurrentClockAdvanceRate = 1.0f;

	TStaticArray<TOptional<FMidiSongPos>, (int32)ECalibratedMusicTimebase::Count> CurrentSongPos;
	TStaticArray<TOptional<FMidiSongPos>, (int32)ECalibratedMusicTimebase::Count> PrevSongPos;

protected:
	
	virtual void OnStart() = 0;
	virtual void OnPause() = 0;
	virtual void OnContinue() = 0;
	virtual void OnStop() = 0;
	
	UE_API int32 GetArrayIndexForTimebase(ECalibratedMusicTimebase Timebase) const;

	UE_API void SetCurrentSongPos(ECalibratedMusicTimebase Timebase, const TOptional<FMidiSongPos>& InSongPos);
	UE_API void SetCurrentSongPosByTime(ECalibratedMusicTimebase Timebase, float InElapsedMs);
	UE_API void SetCurrentSongPosByTick(ECalibratedMusicTimebase Timebase, float InTick);

private:

	UE_API void ResetDefaultSongMaps(float DefaultTempo, int32 DefaultTimeSigNum, int32 DefaultTimeSigDenom);
	virtual bool RefreshCurrentSongPos() = 0;

	uint64 LastUpdateFrame = 0;

	// Set by Continue until the next frame update, so a resume refresh is not a delta.
	bool bResumedSinceUpdate = false;

	EMusicClockState MusicClockState = EMusicClockState::Stopped;

	TWeakObjectPtr<UObject> ContextObj;
};

#undef UE_API
