// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaveformEditorTransportController.h"
#include "Sound/SoundBase.h"

FWaveformEditorTransportController::FWaveformEditorTransportController(UAudioComponent* InAudioComponent)
	: AudioComponent(InAudioComponent)
{
	check(InAudioComponent != nullptr);
	AudioComponentPlayStateChangedDelegateHandle = InAudioComponent->OnAudioPlayStateChangedNative.AddRaw(this, &FWaveformEditorTransportController::HandleAudioComponentPlayStateChanged);
}

FWaveformEditorTransportController::~FWaveformEditorTransportController()
{
	Stop();
	check(AudioComponent != nullptr);
	AudioComponent->OnAudioPlayStateChangedNative.Remove(AudioComponentPlayStateChangedDelegateHandle);
}

void FWaveformEditorTransportController::Play()
{
	if (!CanPlay())
	{
		return;
	}

	if (IsPaused())
	{
		AudioComponent->SetPaused(false);

		if (!bCachedTimeDuringPause)
		{
			return;
		}
		
	}

	AudioComponent->Play(CachedAudioStartTime);	
}

void FWaveformEditorTransportController::Play(const float StartTime)
{
	if (!CanPlay())
	{
		return;
	}

	if (IsPaused())
	{
		AudioComponent->SetPaused(false);
	}

	CacheStartTime(StartTime);
	AudioComponent->Play(CachedAudioStartTime);
}

void FWaveformEditorTransportController::Pause()
{
	AudioComponent->SetPaused(true);
}


void FWaveformEditorTransportController::Stop()
{
	if (!CanStop())
	{
		return;
	}

	AudioComponent->Stop();

	if (IsPaused())
	{
		AudioComponent->SetPaused(false);
	}

	bCachedTimeDuringPause = false;
}

void FWaveformEditorTransportController::TogglePlayback()
{
	if (IsPlaying())
	{
		Pause();
	}
	else
	{
		Play();
	}
}

bool FWaveformEditorTransportController::CanPlay() const
{
	return SoundBaseIsValid();
}

bool FWaveformEditorTransportController::CanStop() const
{
	return (IsPlaying() || IsPaused());
}

bool FWaveformEditorTransportController::IsPaused() const
{
	return AudioComponent->GetPlayState() == EAudioComponentPlayState::Paused;
}

bool FWaveformEditorTransportController::IsPlaying() const
{
	return AudioComponent->GetPlayState() == EAudioComponentPlayState::Playing;
}

void FWaveformEditorTransportController::CacheStartTime(const float StartTime)
{
	ensure(StartTime >= 0.0f);
	CachedAudioStartTime = StartTime;

	if (IsPaused())
	{
		bCachedTimeDuringPause = true;
	}
	else
	{
		bCachedTimeDuringPause = false;
	}
}

void FWaveformEditorTransportController::Seek(const float SeekTime)
{
	AudioComponent->Play(SeekTime);
}

float FWaveformEditorTransportController::GetCachedAudioStartTimeAsPercentage() const
{
	check(AudioComponent != nullptr);

	if (AudioComponent->Sound != nullptr)
	{
		const float SoundDuration = AudioComponent->Sound->Duration; // not GetDuration() to get the raw duration and not INDEFINITELY_LOOPING_DURATION if looping
		if (SoundDuration > 0.0f)
		{
			ensure(CachedAudioStartTime >= 0.0f);
			const float PlaybackPercentage = CachedAudioStartTime / SoundDuration;
			return FGenericPlatformMath::Fmod(PlaybackPercentage, 1.0f);
		}
	}
	
	return 0.0f;
}

const bool FWaveformEditorTransportController::SoundBaseIsValid() const
{
	return AudioComponent->GetSound() != nullptr;
}

void FWaveformEditorTransportController::HandleAudioComponentPlayStateChanged(const UAudioComponent* InAudioComponent, EAudioComponentPlayState NewPlayState)
{
	ensure(InAudioComponent == AudioComponent);

	switch (NewPlayState)
	{
	default:
		break;
	case EAudioComponentPlayState::Stopped:
		bCachedTimeDuringPause = false;
		break;
	}
}
