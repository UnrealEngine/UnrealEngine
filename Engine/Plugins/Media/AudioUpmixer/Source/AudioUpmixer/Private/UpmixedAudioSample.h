// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IMediaAudioSample.h"

/** Interleaved floating point audio sample produced by the upmixer. */
class FUpmixedAudioSample final : public IMediaAudioSample
{
public:
	FUpmixedAudioSample(
		TArray<float>&& InData,
		uint32 InChannels,
		uint32 InSampleRate,
		const FTimespan& InDuration,
		const FMediaTimeStamp& InTime,
		const TOptional<FTimecode>& InTimecode,
		EMediaAudioSampleOutputProtection InOutputProtection)
		: Data(MoveTemp(InData))
		, Channels(InChannels)
		, SampleRate(InSampleRate)
		, Duration(InDuration)
		, Time(InTime)
		, Timecode(InTimecode)
		, OutputProtection(InOutputProtection)
	{
	}

	/**
	 * Scales the frames with a linear ramp that belongs to a longer fade: the gain of frame i of this sample is
	 * (TotalFrames - 1 - (FirstFrame + i)) / (TotalFrames - 1), so the last frame of the fade is zero.
	 *
	 * @param FirstFrame Position of this sample's first frame within the fade.
	 * @param TotalFrames Length of the whole fade in frames.
	 */
	void ApplyFadeOut(uint64 FirstFrame, uint64 TotalFrames)
	{
		if (TotalFrames == 0 || Channels == 0)
		{
			return;
		}
		const uint32 NumFrames = GetFrames();
		const double Step = TotalFrames > 1 ? 1.0 / static_cast<double>(TotalFrames - 1) : 0.0;
		for (uint32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			const double Position = static_cast<double>(FirstFrame + Frame);
			const float Gain = TotalFrames > 1 ? static_cast<float>(FMath::Max(0.0, 1.0 - Position * Step)) : 0.0f;
			for (uint32 Channel = 0; Channel < Channels; ++Channel)
			{
				Data[Frame * Channels + Channel] *= Gain;
			}
		}
	}

	//~ IMediaAudioSample interface

	virtual const void* GetBuffer() override { return Data.GetData(); }
	virtual uint32 GetChannels() const override { return Channels; }
	virtual FTimespan GetDuration() const override { return Duration; }
	virtual EMediaAudioSampleFormat GetFormat() const override { return EMediaAudioSampleFormat::Float; }
	virtual uint32 GetFrames() const override { return Channels ? Data.Num() / Channels : 0; }
	virtual uint32 GetSampleRate() const override { return SampleRate; }
	virtual FMediaTimeStamp GetTime() const override { return Time; }
	virtual TOptional<FTimecode> GetTimecode() const override { return Timecode; }
	virtual EMediaAudioSampleOutputProtection GetOutputProtection() const override { return OutputProtection; }

private:
	TArray<float> Data;
	uint32 Channels;
	uint32 SampleRate;
	FTimespan Duration;
	FMediaTimeStamp Time;
	TOptional<FTimecode> Timecode;
	EMediaAudioSampleOutputProtection OutputProtection;
};
