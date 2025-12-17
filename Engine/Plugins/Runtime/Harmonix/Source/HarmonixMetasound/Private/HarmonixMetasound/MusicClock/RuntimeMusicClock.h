// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "HarmonixMetasound/MusicClock/MusicClock.h"
#include "HarmonixMetasound/Subsystems/MidiClockUpdateSubsystem.h"
#include "HarmonixMetasound/Components/MusicClockTypes.h"
#include "MetasoundGeneratorHandle.h"

namespace Harmonix
{
	
class FWorldTimeSourceController;

/**
 * A Music Clock that uses an external "Time Source" and maps the time to a given "Tempo Midi Map"
 *
 * NOTE: Currently, this clock only takes a MIDI Map and uses a "Real Time" Source.
 * TODO: Make this usable with other Time Sources so that it's not simply a "Wall Clock"
 */
class FRuntimeMusicClock : public FMusicClock
{
public:
	FRuntimeMusicClock(UObject* WorldContextObj, const FWallClockMusicClockSettings& Settings);

	virtual TOptional<FVector> TryGetAudioSourceLocation() const override;

	virtual void Disconnect() override;
	virtual bool RefreshCurrentSongPos() override;
	virtual void OnStart() override;
	virtual void OnPause() override;
	virtual void OnContinue() override;
	virtual void OnStop() override;
	virtual const ISongMapEvaluator* GetCurrentSongMapEvaluator() const override;
	
	virtual bool LoopedThisFrame(ECalibratedMusicTimebase Timebase) const override { return false; }
	virtual bool SeekedThisFrame(ECalibratedMusicTimebase Timebase) const override { return false; }

#if !UE_BUILD_SHIPPING
	virtual FString GetDisplayName() const override;
#endif

private:
	TWeakObjectPtr<UMidiFile> TempoMapMidi;

	// TODO: Replace with generic ITimeSource once Transport Controls on the Music Clock are removed
	TSharedPtr<FWorldTimeSourceController> WorldTimeSource;
};
}