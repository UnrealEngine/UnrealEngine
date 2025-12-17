// Copyright Epic Games, Inc. All Rights Reserved.
#include "HarmonixMetasound/MusicClock/RuntimeMusicClock.h"
#include "Harmonix.h"
#include "HarmonixMetasound/MusicClock/WorldTimeSourceController.h"
#include "HarmonixMidi/MidiFile.h"

Harmonix::FRuntimeMusicClock::FRuntimeMusicClock(UObject* WorldContextObj, const FWallClockMusicClockSettings& Settings)
	: FMusicClock(WorldContextObj, Settings)
{
	TempoMapMidi = Settings.TempoMap;
	WorldTimeSource = MakeShared<FWorldTimeSourceController>(WorldContextObj);
}

TOptional<FVector> Harmonix::FRuntimeMusicClock::TryGetAudioSourceLocation() const
{
	return {};
}

void Harmonix::FRuntimeMusicClock::Disconnect()
{
	TempoMapMidi = nullptr;
}

bool Harmonix::FRuntimeMusicClock::RefreshCurrentSongPos()
{
	check(IsInGameThread());
	WorldTimeSource->Update();

	double SourceTime = WorldTimeSource->GetCurrentTime();
	CurrentClockAdvanceRate = WorldTimeSource->GetSpeed();
	const ISongMapEvaluator* Maps = GetCurrentSongMapEvaluator();
	check(Maps);

	// Set Experienced time here, as this code is running on the GameThread, near the same time as input is processed
	SetCurrentSongPosByTime(ECalibratedMusicTimebase::ExperiencedTime, (float)(SourceTime * 1000.0), *Maps);
	SetCurrentSongPosByTime(ECalibratedMusicTimebase::RawAudioRenderTime, GetCurrentSongPos(ECalibratedMusicTimebase::ExperiencedTime).SecondsIncludingCountIn * 1000.0f + FHarmonixModule::GetMeasuredUserExperienceAndReactionToAudioRenderOffsetMs(), *Maps);
	SetCurrentSongPosByTime(ECalibratedMusicTimebase::VideoRenderTime, GetCurrentSongPos(ECalibratedMusicTimebase::RawAudioRenderTime).SecondsIncludingCountIn * 1000.0f - FHarmonixModule::GetMeasuredVideoToAudioRenderOffsetMs(), *Maps);
	SetCurrentSongPos(ECalibratedMusicTimebase::AudioRenderTime, GetCurrentSongPos(ECalibratedMusicTimebase::RawAudioRenderTime));

	const FMidiSongPos& CurrentSmoothedAudioRenderSongPos = GetCurrentSongPos(ECalibratedMusicTimebase::AudioRenderTime);
	UpdateMusicPlaybackRate(CurrentSmoothedAudioRenderSongPos.Tempo, CurrentClockAdvanceRate, CurrentSmoothedAudioRenderSongPos.TimeSigNumerator, CurrentSmoothedAudioRenderSongPos.TimeSigDenominator);

	return true;
}

void Harmonix::FRuntimeMusicClock::OnStart()
{
	check(IsInGameThread());
	WorldTimeSource->Start();
}

void Harmonix::FRuntimeMusicClock::OnPause()
{
	check(IsInGameThread());
	WorldTimeSource->Pause();
}

void Harmonix::FRuntimeMusicClock::OnContinue()
{
	check(IsInGameThread());
	WorldTimeSource->Continue();
}

void Harmonix::FRuntimeMusicClock::OnStop()
{
	check(IsInGameThread());
	WorldTimeSource->Stop();
}

const ISongMapEvaluator* Harmonix::FRuntimeMusicClock::GetCurrentSongMapEvaluator() const
{
	check(IsInGameThread());
	if (TempoMapMidi.IsValid())
	{
		return TempoMapMidi->GetSongMaps();
	}
	return &DefaultMaps;
}

#if !UE_BUILD_SHIPPING
FString Harmonix::FRuntimeMusicClock::GetDisplayName() const
{
	return FString::Printf(TEXT("RuntimeMusicClock: %s: %.3f bpm"), *WorldTimeSource->GetDisplayName(), GetBeatsPerMinute());
}
#endif
