// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CEF/CEFAudioHandler.h"

#if WITH_CEF3 && WITH_ENGINE

#include "AudioDefines.h"
#include "AudioDevice.h"
#include "CEF/CEFBrowserApp.h"
#include "CEFBrowserClosureTask.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Misc/ScopeLock.h"
#include "Sound/AudioSettings.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/Package.h"

namespace
{
	/** How long the page must stay silent before its voice stops. */
	constexpr int32 SilenceSecondsBeforeVoiceStops = 2;

	/** How often the game thread checks that the voice is still playing, on the active device, while it should be. */
	constexpr int32 PlaybackCheckIntervalSeconds = 1;

	/** Queued audio beyond which a voice being (re)started drops it, rather than playing that far behind the page from then on. */
	constexpr int32 MaxStartBacklogMilliseconds = 200;

	/** Queued audio beyond which packets are dropped, bounding memory while the voice can't play at all. */
	constexpr int32 MaxBacklogSeconds = 1;
}

FCEFAudioHandler::FCEFAudioHandler() = default;

FCEFAudioHandler::~FCEFAudioHandler() = default;

void FCEFAudioHandler::Shutdown()
{
	check(IsInGameThread());

	bPlaybackWanted = false;
	if (AudioComponent)
	{
		AudioComponent->Stop();
	}

	AudioComponent.Reset();

	FScopeLock Lock(&SoundWaveLock);
	SoundWave.Reset();
}

bool FCEFAudioHandler::GetAudioParameters(CefRefPtr<CefBrowser> Browser, CefAudioParameters& Params)
{
	check(IsInGameThread());

	if (!GEngine || !GEngine->UseSound())
	{
		return false;
	}

	// CEF asks again each time a capture session starts, so the sound is only set up once.
	if (!AudioComponent)
	{
		FAudioDeviceHandle AudioDevice = GEngine->GetActiveAudioDevice();
		if (!AudioDevice.IsValid())
		{
			return false;
		}

		// CEF converts to whatever we ask for, so request the mixer's own format to avoid a second resample in the mixer.
		NumChannels = 2;
		SampleRate = FMath::RoundToInt32(AudioDevice->GetSampleRate());

		USoundWaveProcedural* NewSoundWave = CreateSoundWave();

		FAudioDevice::FCreateComponentParams ComponentParams(AudioDevice.GetAudioDevice());
		ComponentParams.bAutoDestroy = false;
		ComponentParams.bPlay = false;
		UAudioComponent* NewAudioComponent = FAudioDevice::CreateComponent(NewSoundWave, ComponentParams);
		if (!NewAudioComponent)
		{
			return false;
		}

		NewAudioComponent->bIsUISound = true;
		NewAudioComponent->bAllowSpatialization = false;
		// A sound with no world is stopped by every world's audio flush, such as on level travel, which the browser can outlive.
		NewAudioComponent->bIgnoreForFlushing = true;
		NewAudioComponent->SoundClassOverride = GetDefault<UAudioSettings>()->GetDefaultMediaSoundClass();

		AudioComponent.Reset(NewAudioComponent);

		FScopeLock Lock(&SoundWaveLock);
		SoundWave.Reset(NewSoundWave);
	}

	Params.channel_layout = CEF_CHANNEL_LAYOUT_STEREO;
	Params.sample_rate = SampleRate;

	// Without capture running from browser creation, the page is already playing to the OS device when CEF calls this,
	// and Chromium mutes that output as soon as capture starts. Starting the voice now, before the capture stream even
	// exists, keeps the gap between the OS output going quiet and the mixer playing the captured audio as short as
	// possible. If the page is silent instead, the voice stops again once the silence lasts.
	bPlaybackWanted = true;
	StartPlayback();
	return true;
}

USoundWaveProcedural* FCEFAudioHandler::CreateSoundWave() const
{
	USoundWaveProcedural* NewSoundWave = NewObject<USoundWaveProcedural>(GetTransientPackage());
	NewSoundWave->SetSampleRate(SampleRate);
	NewSoundWave->NumChannels = NumChannels;
	NewSoundWave->Duration = INDEFINITELY_LOOPING_DURATION;
	NewSoundWave->bLooping = true;
	// The stream is silent between sounds, and a procedural source that gets virtualized can't resume its stream.
	NewSoundWave->VirtualizationMode = EVirtualizationMode::PlayWhenSilent;
	return NewSoundWave;
}

void FCEFAudioHandler::OnAudioStreamStarted(CefRefPtr<CefBrowser> Browser, const CefAudioParameters& Params, int Channels)
{
	UE_LOGF(LogCEFBrowser, Verbose, "Browser audio stream started: %d channels at %d Hz, %d frames per buffer.", Channels, Params.sample_rate, Params.frames_per_buffer);

	bStreamFormatMatches = (Channels == NumChannels && Params.sample_rate == SampleRate);
	UE_CLOGF(!bStreamFormatMatches, LogCEFBrowser, Warning, "Browser audio stream started with %d channels at %d Hz instead of the requested %d channels at %d Hz, its audio will be dropped.",
		Channels, Params.sample_rate, NumChannels, SampleRate);

	SilentFrames = 0;
	FramesSincePlaybackCheck = 0;
}

void FCEFAudioHandler::OnAudioStreamPacket(CefRefPtr<CefBrowser> Browser, const float** Data, int Frames, int64_t Pts)
{
	if (!bStreamFormatMatches || Frames <= 0)
	{
		return;
	}

	const int32 NumSamples = Frames * NumChannels;
	InterleavedPCM.SetNumUninitialized(NumSamples, EAllowShrinking::No);
	bool bIsSilent = true;
	for (int32 FrameIndex = 0; FrameIndex < Frames; ++FrameIndex)
	{
		for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex)
		{
			const float Sample = FMath::Clamp(Data[ChannelIndex][FrameIndex], -1.0f, 1.0f);
			const int16 PCMSample = static_cast<int16>(Sample * 32767.0f);
			InterleavedPCM[FrameIndex * NumChannels + ChannelIndex] = PCMSample;
			bIsSilent &= (PCMSample == 0);
		}
	}

	if (!UpdateVoiceForPacket(Frames, bIsSilent))
	{
		return;
	}

	FScopeLock Lock(&SoundWaveLock);
	if (SoundWave && SoundWave->GetAvailableAudioByteCount() < MaxBacklogSeconds * GetBytesPerSecond())
	{
		SoundWave->QueueAudio(reinterpret_cast<const uint8*>(InterleavedPCM.GetData()), NumSamples * sizeof(int16));
	}
}

bool FCEFAudioHandler::UpdateVoiceForPacket(int32 Frames, bool bIsSilent)
{
	if (!bIsSilent)
	{
		SilentFrames = 0;
		if (!bPlaybackWanted.exchange(true))
		{
			// The packets queued while the voice starts are played once it does, so none are lost.
			FramesSincePlaybackCheck = 0;
			PostToGameThread([this]() { StartPlayback(); });
			return true;
		}
	}
	else
	{
		if (!bPlaybackWanted)
		{
			return false;
		}

		// Short silences are queued like any other audio, keeping the page's timing, rather than stopping the voice.
		SilentFrames += Frames;
		if (SilentFrames >= SampleRate * SilenceSecondsBeforeVoiceStops)
		{
			bPlaybackWanted = false;
			PostToGameThread([this]() { StopPlayback(); });
			return false;
		}
	}

	// Nothing reports the engine stopping the voice (a full audio flush, voice limits, its device going away) or the active
	// device changing, so have the game thread check regularly while the voice should be playing.
	FramesSincePlaybackCheck += Frames;
	if (FramesSincePlaybackCheck >= SampleRate * PlaybackCheckIntervalSeconds)
	{
		FramesSincePlaybackCheck = 0;
		PostToGameThread([this]() { StartPlayback(); });
	}
	return true;
}

void FCEFAudioHandler::OnAudioStreamStopped(CefRefPtr<CefBrowser> Browser)
{
	UE_LOGF(LogCEFBrowser, Verbose, "Browser audio stream stopped.");

	bPlaybackWanted = false;
	StopPlayback();
}

void FCEFAudioHandler::OnAudioStreamError(CefRefPtr<CefBrowser> Browser, const CefString& Message)
{
	UE_LOGF(LogCEFBrowser, Warning, "Browser audio stream error: %ls", WCHAR_TO_TCHAR(Message.ToWString().c_str()));

	// CEF stops the stream on error without necessarily calling OnAudioStreamStopped, and this can be called off the UI thread.
	bPlaybackWanted = false;
	PostToGameThread([this]() { StopPlayback(); });
}

void FCEFAudioHandler::PostToGameThread(TFunction<void()> Task)
{
	// The closure task keeps this handler alive until Task has run.
	CefPostTask(TID_UI, new FCEFBrowserClosureTask(this, MoveTemp(Task)));
}

int32 FCEFAudioHandler::GetBytesPerSecond() const
{
	return SampleRate * NumChannels * static_cast<int32>(sizeof(int16));
}

void FCEFAudioHandler::StartPlayback()
{
	check(IsInGameThread());

	// The stream may have stopped again before this deferred start ran.
	if (!bPlaybackWanted || !AudioComponent || !GEngine)
	{
		return;
	}

	// Play on the active device rather than the main one: during PIE the editor mutes every device but the PIE world's.
	FAudioDeviceHandle ActiveDevice = GEngine->GetActiveAudioDevice();
	if (!ActiveDevice.IsValid())
	{
		return;
	}

	const Audio::FDeviceId ActiveDeviceId = ActiveDevice.GetDeviceID();
	if (AudioComponent->IsPlaying() && AudioComponent->AudioDeviceID == ActiveDeviceId)
	{
		return;
	}

	AudioComponent->Stop();

	// Audio piles up while nothing plays the wave, such as after the engine stopped the voice: drop it, or the page
	// would be heard that far behind from now on.
	const int32 MaxStartBacklogBytes = GetBytesPerSecond() * MaxStartBacklogMilliseconds / 1000;
	if (SoundWave->GetAvailableAudioByteCount() > MaxStartBacklogBytes)
	{
		USoundWaveProcedural* NewSoundWave = CreateSoundWave();
		{
			FScopeLock Lock(&SoundWaveLock);
			SoundWave.Reset(NewSoundWave);
		}
		AudioComponent->SetSound(NewSoundWave);
	}

	AudioComponent->AudioDeviceID = ActiveDeviceId;
	AudioComponent->Play();
}

void FCEFAudioHandler::StopPlayback()
{
	check(IsInGameThread());

	if (!AudioComponent)
	{
		return;
	}

	// Whatever the stopped voice didn't consume would play at the start of the next one, delaying it a bit more each
	// time, so switch to an empty wave. ResetAudio can't be used: it empties the queue from this thread while the
	// audio render thread may still be consuming it until the stop takes effect.
	USoundWaveProcedural* NewSoundWave = CreateSoundWave();
	{
		// Decided under the lock packets are queued with: if the page made sound again before this deferred stop ran,
		// its audio is on the current wave and the voice keeps playing, otherwise new packets go to the empty wave.
		FScopeLock Lock(&SoundWaveLock);
		if (bPlaybackWanted)
		{
			return;
		}
		SoundWave.Reset(NewSoundWave);
	}

	AudioComponent->Stop();
	AudioComponent->SetSound(NewSoundWave);
}

#endif // WITH_CEF3 && WITH_ENGINE
