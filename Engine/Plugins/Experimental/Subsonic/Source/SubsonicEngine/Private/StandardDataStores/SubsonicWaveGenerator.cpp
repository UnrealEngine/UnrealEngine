// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicWaveGenerator.h"

#include "AudioMixerDevice.h"
#include "Containers/Array.h"
#include "DSP/MultichannelBuffer.h"
#include "Math/UnrealMathUtility.h"
#include "Sound/SoundGenerator.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProxyPlayer.h"
#include "SubsonicCoreLog.h"

namespace UE::Subsonic
{
	namespace WaveGeneratorPrivate
	{
		void Interleave(const Audio::FMultichannelBufferView& Input, float* Output, const int32 NumOutputSamples)
		{
			check(Input.IsEmpty() || NumOutputSamples == Input.Num() * Input[0].Num());
			for (int32 ChannelIndex = 0; ChannelIndex < Input.Num(); ++ChannelIndex)
			{
				float* OutputSample = Output + ChannelIndex;
				TArrayView<float> InputChannel = Input[ChannelIndex];
				for (float Sample : InputChannel)
				{
					*OutputSample = Sample;
					OutputSample += Input.Num();
				}
			}
		}
	}

	FWaveGenerator::FWaveGenerator(TSharedRef<const FSoundWaveData> SoundWaveData, Audio::FMixerDevice* MixerDevice)
		: WaveName(SoundWaveData->GetPackageName())
		, bIsSeekable(SoundWaveData->IsSeekable())
	{
		const float SampleRate = MixerDevice->GetSampleRate();
		FSoundWaveProxyPlayer::FSettings Settings(SampleRate, SoundWaveData->GetNumChannels());
		Player = FSoundWaveProxyPlayer::Create(Settings);
		Player->SetSoundWave(SoundWaveData);
	}

	FWaveGenerator::~FWaveGenerator()
	{
	}

	int32 FWaveGenerator::OnGenerateAudio(float* OutAudio, int32 InNumSamples)
	{
		const int32 NumChannels = GetNumChannels();
		check(InNumSamples >= 0 && NumChannels > 0 && InNumSamples % NumChannels == 0);
		const int32 NumFrames = InNumSamples / NumChannels;

		Audio::FMultichannelBuffer TempBuffer;
		for (int32 i = 0; i < NumChannels; ++i)
		{
			Audio::FAlignedFloatBuffer ChannelBuffer;
			ChannelBuffer.SetNumUninitialized(NumFrames);
			TempBuffer.Add(MoveTemp(ChannelBuffer));
		}

		Audio::FMultichannelBufferView TempBufferView = Audio::MakeMultichannelBufferView(TempBuffer);
		Player->RenderMultiChannelAudio(TempBufferView);
		WaveGeneratorPrivate::Interleave(TempBufferView, OutAudio, InNumSamples);

		return InNumSamples;
	}

	int32 FWaveGenerator::GetNumChannels() const
	{
		return Player->GetSourceNumChannels();
	}

	bool FWaveGenerator::IsFinished() const
	{
		return Player->IsFinished();
	}

	float FWaveGenerator::GetDurationSeconds() const
	{
		return Player->IsPlayerValid() ? Player->GetSourceDuration() : 0.0f;
	}

	float FWaveGenerator::GetPlaybackSeconds() const
	{
		return Player->GetCurrentPlaybackTimeSeconds();
	}

	bool FWaveGenerator::SetLoopWindow(float StartSeconds, float StopSeconds)
	{
		if (!bIsSeekable)
		{
			UE_LOGF(LogSubsonic, Warning, "Playing '%ls' once: Loop needs a wave that can seek, and this one cannot.", *WaveName.ToString())
			return false;
		}

		// FSoundWaveProxyPlayer asserts on a loop that ends at or before its start, which it can compute for a start less
		// than its 0.05 second minimum loop before the end.
		constexpr float MinLoopSeconds = 0.05f;

		const float DurationSeconds = GetDurationSeconds();
		if (DurationSeconds <= 0.0f)
		{
			return false;
		}

		if (StartSeconds < 0.0f || StartSeconds > DurationSeconds - MinLoopSeconds)
		{
			Player->SetLoop(true);
			return true;
		}

		Player->SetLoop(true, StartSeconds, StopSeconds > StartSeconds ? StopSeconds - StartSeconds : -1.0f);
		return true;
	}

	void FWaveGenerator::SeekToSeconds(float Seconds)
	{
		if (Seconds <= 0.0f || !Player->IsPlayerValid())
		{
			return;
		}

		// The player warns on every seek a wave cannot take, so only a seekable wave is asked.
		if (bIsSeekable && Player->SeekToTime(Seconds))
		{
			return;
		}

		constexpr int32 DiscardBlockFrames = 1024;
		const int32 NumChannels = GetNumChannels();
		const float OutputSampleRate = Player->GetOutputSampleRate();
		if (NumChannels <= 0 || OutputSampleRate <= 0.0f)
		{
			return;
		}

		TArray<float> Discarded;
		Discarded.SetNumUninitialized(DiscardBlockFrames * NumChannels);

		// Bounded, in case the player stops advancing short of the target.
		const int32 MaxBlocks = FMath::CeilToInt32(Seconds * OutputSampleRate / DiscardBlockFrames) + 1;
		for (int32 Block = 0; Block < MaxBlocks && !Player->IsFinished(); ++Block)
		{
			const float RemainingSeconds = Seconds - Player->GetCurrentPlaybackTimeSeconds();
			if (RemainingSeconds <= 0.0f)
			{
				break;
			}

			const int32 NumFrames = FMath::Clamp(FMath::CeilToInt32(RemainingSeconds * OutputSampleRate), 1, DiscardBlockFrames);
			OnGenerateAudio(Discarded.GetData(), NumFrames * NumChannels);
		}
	}
} // namespace UE::Subsonic