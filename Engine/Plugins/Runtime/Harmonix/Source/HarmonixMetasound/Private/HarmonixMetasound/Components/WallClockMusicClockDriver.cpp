// Copyright Epic Games, Inc. All Rights Reserved.
#include "WallClockMusicClockDriver.h"
#include "Harmonix.h"

TOptional<FVector> FWallClockMusicClockDriver::TryGetAudioSourceLocation() const
{
	return {};
}

void FWallClockMusicClockDriver::Disconnect()
{
	TempoMapMidi = nullptr;
}

bool FWallClockMusicClockDriver::RefreshCurrentSongPos()
{
	check(IsInGameThread());
	double RunTime = GetWallClockTime() - StartTimeSecs;

	const ISongMapEvaluator& Maps = GetCurrentSongMapEvaluator();

	// Experienced time is the wall clock here, as this code is running on the GameThread, near the same time as input is processed
	const float ExperiencedMs = static_cast<float>(RunTime * 1000.0);
	const float AudioRenderMs = ExperiencedMs + FHarmonixModule::GetMeasuredUserExperienceAndReactionToAudioRenderOffsetMs();

	// The raw and smoothed audio render positions are the same.
	FMidiSongPos AudioRenderSongPos;
	AudioRenderSongPos.SetByTime(AudioRenderMs, Maps);
	SetCurrentSongPosByTime(ECalibratedMusicTimebase::ExperiencedTime, ExperiencedMs / 1000.0f);
	SetCurrentSongPos(ECalibratedMusicTimebase::RawAudioRenderTime, AudioRenderSongPos);
	SetCurrentSongPos(ECalibratedMusicTimebase::AudioRenderTime, AudioRenderSongPos);
	SetCurrentSongPosByTime(ECalibratedMusicTimebase::VideoRenderTime, (AudioRenderMs - FHarmonixModule::GetMeasuredVideoToAudioRenderOffsetMs()) / 1000.0f);

	return true;
}

void FWallClockMusicClockDriver::OnStart()
{
	check(IsInGameThread());
	StartTimeSecs = GetWallClockTime() - StartPositionSecs;
	
	PauseTimeSecs = 0.0;
}

void FWallClockMusicClockDriver::OnPause()
{
	check(IsInGameThread());
	PauseTimeSecs = GetWallClockTime();
}

void FWallClockMusicClockDriver::OnContinue()
{
	check(IsInGameThread());
	double CurrentTime = GetWallClockTime();
	StartTimeSecs += (CurrentTime - PauseTimeSecs);
	PauseTimeSecs = 0.0;
	RefreshCurrentSongPos();
}

const ISongMapEvaluator& FWallClockMusicClockDriver::GetCurrentSongMapEvaluator() const
{
	check(IsInGameThread());
	if (TempoMapMidi.IsValid())
	{
		return *TempoMapMidi->GetSongMaps();
	}
	return DefaultMaps;
}

#if !UE_BUILD_SHIPPING
FString FWallClockMusicClockDriver::GetDisplayName() const
{
	if (const TOptional<FMidiSongPos>& SongPos = TryGetCurrentSongPos(ECalibratedMusicTimebase::AudioRenderTime))
	{
		return FString::Printf(TEXT("Wall: %.3f bpm"), SongPos->GetAuthoredBeatsPerMinute());
	}
	return TEXT("Wall: no position");
}
#endif
