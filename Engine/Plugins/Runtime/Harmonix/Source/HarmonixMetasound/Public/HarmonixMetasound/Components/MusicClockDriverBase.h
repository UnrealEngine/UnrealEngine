// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "HarmonixMetasound/Components/MusicClockComponent.h"
#include "HarmonixMetasound/Components/MusicClockTypes.h"
#include "Harmonix/MusicalTimebase.h"
#include "HarmonixMidi/MidiSongPos.h"
#include "HarmonixMidi/SongMaps.h"

struct FMusicClockSettingsBase;
struct ISongMapEvaluator;

#define UE_API HARMONIXMETASOUND_API

class FMusicClockDriverBase : public TSharedFromThis<FMusicClockDriverBase>
{
public:
	UE_API FMusicClockDriverBase(UObject* WorldContextObject, const FMusicClockSettingsBase& Settings);
	UE_API virtual ~FMusicClockDriverBase();

	UE_API void EnsureClockIsValidForGameFrame();

	virtual bool CalculateSongPosWithOffset(float MsOffset, ECalibratedMusicTimebase Timebase, FMidiSongPos& OutResult) const = 0;

	UE_API double GetWallClockTime() const;

	EMusicClockState GetState() const { return MusicClockState; }
	UE_API const FMidiSongPos& GetCurrentSongPos(ECalibratedMusicTimebase Timebase) const;
	UE_API const FMidiSongPos& GetPreviousSongPos(ECalibratedMusicTimebase Timebase) const;

	UE_API void Start();
	UE_API void Pause();
	UE_API void Continue();
	UE_API void Stop();
	
	virtual const ISongMapEvaluator* GetCurrentSongMapEvaluator() const = 0;

	virtual bool LoopedThisFrame(ECalibratedMusicTimebase Timebase) const = 0;
	virtual bool SeekedThisFrame(ECalibratedMusicTimebase Timebase) const = 0;

	virtual void Disconnect() = 0;

	UE_API void UpdateMusicPlaybackRate(float InTempo, float InClockAdvanceRate, int32 InTimeSigNum, int32 InTimeSigDenom);

	// This returns our BeatsPerMinute which is our true beats, not quarter notes.
	UE_API float GetBeatsPerMinute() const;
	
	FSongMaps DefaultMaps;
	
	// Note that tempo is MidiTempo, quarter notes per minute.
	float Tempo = 0.0f;
	int TimeSignatureNum = 0;
	int TimeSignatureDenom = 0;

	float CurrentBeatsPerSecond = 0.0f;
	float CurrentBarsPerSecond = 0.0f;

	FMidiSongPos CurrentSmoothedAudioRenderSongPos;
	FMidiSongPos CurrentVideoRenderSongPos;
	FMidiSongPos CurrentPlayerExperiencedSongPos;
	FMidiSongPos CurrentRawAudioRenderSongPos;
	
	FMidiSongPos PrevRawAudioRenderSongPos;
	FMidiSongPos PrevAudioRenderSongPos;
	FMidiSongPos PrevPlayerExperiencedSongPos;
	FMidiSongPos PrevVideoRenderSongPos;
	
	float CurrentClockAdvanceRate = 1.0f;

	// TODO shouldn't these deltas be rolled into the MidiSongPos?
	float RawAudioRenderDeltaBarF = 0.0f;
	float RawAudioRenderDeltaBeatF = 0.0f;
	float AudioRenderDeltaBarF = 0.0f;
	float AudioRenderDeltaBeatF = 0.0f;
	float PlayerExperienceDeltaBarF = 0.0f;
	float PlayerExperienceDeltaBeatF = 0.0f;
	float VideoRenderDeltaBarF = 0.0f;
	float VideoRenderDeltaBeatF = 0.0f;
	
protected:
	
	virtual void OnStart() = 0;
	virtual void OnPause() = 0;
	virtual void OnContinue() = 0;
	virtual void OnStop() = 0;
	
private:

	UE_API void ResetDefaultSongMaps(float DefaultTempo, int32 DefaultTimeSigNum, int32 DefaultTimeSigDenom);
	virtual bool RefreshCurrentSongPos() = 0;
	UE_API void UpdateBeatsAndBarsPerSecond();

	uint64 LastUpdateFrame = 0;

	EMusicClockState MusicClockState = EMusicClockState::Stopped;

	TWeakObjectPtr<UObject> ContextObj;
};

#undef UE_API
