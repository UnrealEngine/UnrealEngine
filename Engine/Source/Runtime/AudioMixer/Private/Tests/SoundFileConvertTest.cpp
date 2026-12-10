// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Audio.h"
#include "Math/UnrealMathUtility.h"
#include "SoundFileIO/SoundFile.h"
#include "SoundFileIO/SoundFileIO.h"
#include "SoundFileIO/SoundFileIOEnums.h"
#include "SoundFileIO/SoundFileIOManager.h"

namespace SoundFileConvertSpecPrivate
{
	constexpr int32 SampleRate = 48000;
	constexpr int32 NumFrames = SampleRate;

	// One tone per WAV-order channel: FL FR FC LFE BL BR SL SR. The LFE tone stays low because Opus low-passes that channel.
	constexpr float WavChannelFrequencies[] = { 300.0f, 500.0f, 700.0f, 60.0f, 900.0f, 1100.0f, 1300.0f, 1500.0f };

	// Goertzel power of Frequency in one channel of interleaved 16-bit samples.
	float GetTonePower(TConstArrayView<int16> Interleaved, int32 NumChannels, int32 Channel, float Frequency)
	{
		const float Coefficient = 2.0f * FMath::Cos(2.0f * UE_PI * Frequency / SampleRate);
		float Previous = 0.0f;
		float BeforePrevious = 0.0f;
		for (int32 Index = Channel; Index < Interleaved.Num(); Index += NumChannels)
		{
			const float Current = Interleaved[Index] / 32768.0f + Coefficient * Previous - BeforePrevious;
			BeforePrevious = Previous;
			Previous = Current;
		}
		return Previous * Previous + BeforePrevious * BeforePrevious - Coefficient * Previous * BeforePrevious;
	}

	TArray<Audio::ESoundFileChannelMap::Type> GetWavChannelMap(int32 NumChannels)
	{
		using ESpeaker = Audio::ESoundFileChannelMap::Type;
		if (NumChannels == 6)
		{
			return { ESpeaker::LEFT, ESpeaker::RIGHT, ESpeaker::CENTER, ESpeaker::LFE, ESpeaker::SIDE_LEFT, ESpeaker::SIDE_RIGHT };
		}
		return { ESpeaker::LEFT, ESpeaker::RIGHT, ESpeaker::CENTER, ESpeaker::LFE, ESpeaker::BACK_LEFT, ESpeaker::BACK_RIGHT, ESpeaker::SIDE_LEFT, ESpeaker::SIDE_RIGHT };
	}

	// Vorbis order for 5.1 is FL FC FR RL RR LFE and for 7.1 FL FC FR SL SR RL RR LFE. Each entry is where WAV channel N is stored.
	constexpr int32 VorbisFivePointOne[] = { 0, 2, 1, 5, 3, 4 };
	constexpr int32 VorbisSevenPointOne[] = { 0, 2, 1, 7, 5, 6, 3, 4 };
	constexpr int32 WavFivePointOne[] = { 0, 1, 2, 3, 4, 5 };
}

BEGIN_DEFINE_SPEC(
	FSoundFileConvertSpec,
	TEXT("Audio.SoundFileIO.ConvertAudioToWav"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// Encodes a file whose stored channel StoredChannelForWavChannel[N] carries WAV channel N's tone.
	bool Encode(int32 FormatFlags, TConstArrayView<int32> StoredChannelForWavChannel, TArray<uint8>& OutEncoded)
	{
		using namespace SoundFileConvertSpecPrivate;

		const int32 NumChannels = StoredChannelForWavChannel.Num();
		TArray<float> Interleaved;
		Interleaved.SetNumZeroed(NumFrames * NumChannels);
		for (int32 WavChannel = 0; WavChannel < NumChannels; ++WavChannel)
		{
			const int32 StoredChannel = StoredChannelForWavChannel[WavChannel];
			for (int32 Frame = 0; Frame < NumFrames; ++Frame)
			{
				// Double, so the phase stays exact over a whole second of audio.
				const double Phase = 2.0 * UE_DOUBLE_PI * WavChannelFrequencies[WavChannel] * Frame / SampleRate;
				Interleaved[Frame * NumChannels + StoredChannel] = 0.25f * static_cast<float>(FMath::Sin(Phase));
			}
		}

		Audio::FSoundFileDescription FileDescription;
		FileDescription.NumChannels = NumChannels;
		FileDescription.NumFrames = NumFrames;
		FileDescription.SampleRate = SampleRate;
		FileDescription.FormatFlags = FormatFlags;

		Audio::FSoundFileIOManager SoundFileIOManager;
		TSharedPtr<Audio::ISoundFileWriter> Writer = SoundFileIOManager.CreateSoundFileWriter();
		if (!TestTrue(TEXT("Writer init"), Writer->Init(FileDescription, GetWavChannelMap(NumChannels), 1.0) == Audio::ESoundFileError::Type::NONE))
		{
			return false;
		}

		Audio::SoundFileCount SamplesWritten = 0;
		TestTrue(TEXT("Write"), Writer->WriteSamples(Interleaved.GetData(), Interleaved.Num(), SamplesWritten) == Audio::ESoundFileError::Type::NONE);
		Writer->Release();

		TArray<uint8>* Data = nullptr;
		Writer->GetData(&Data);
		if (Data == nullptr || Data->IsEmpty())
		{
			AddError(TEXT("Writer produced no encoded data"));
			return false;
		}
		OutEncoded = *Data;
		return true;
	}

	void ExpectWavChannelOrder(int32 FormatFlags, TConstArrayView<int32> StoredChannelForWavChannel)
	{
		using namespace SoundFileConvertSpecPrivate;

		TArray<uint8> Encoded;
		if (!Encode(FormatFlags, StoredChannelForWavChannel, Encoded))
		{
			return;
		}

		TArray<uint8> Wave;
		if (!TestTrue(TEXT("ConvertAudioToWav"), Audio::SoundFileUtils::ConvertAudioToWav(Encoded, Wave)))
		{
			return;
		}

		FWaveModInfo WaveInfo;
		if (!TestTrue(TEXT("Read converted wave"), WaveInfo.ReadWaveInfo(Wave.GetData(), Wave.Num())))
		{
			return;
		}

		const int32 NumChannels = StoredChannelForWavChannel.Num();
		if (!TestEqual(TEXT("Channels"), static_cast<int32>(*WaveInfo.pChannels), NumChannels) || !TestEqual(TEXT("Bits per sample"), static_cast<int32>(*WaveInfo.pBitsPerSample), 16))
		{
			return;
		}

		const TConstArrayView<int16> Samples(reinterpret_cast<const int16*>(WaveInfo.SampleDataStart), WaveInfo.SampleDataSize / sizeof(int16));
		for (int32 WavChannel = 0; WavChannel < NumChannels; ++WavChannel)
		{
			int32 LoudestTone = INDEX_NONE;
			float LoudestPower = 0.0f;
			for (int32 Tone = 0; Tone < NumChannels; ++Tone)
			{
				const float Power = GetTonePower(Samples, NumChannels, WavChannel, WavChannelFrequencies[Tone]);
				if (Power > LoudestPower)
				{
					LoudestPower = Power;
					LoudestTone = Tone;
				}
			}
			TestEqual(FString::Printf(TEXT("Source channel heard on WAV channel %d"), WavChannel), LoudestTone, WavChannel);
		}
	}

END_DEFINE_SPEC(FSoundFileConvertSpec)

void FSoundFileConvertSpec::Define()
{
	using namespace SoundFileConvertSpecPrivate;

	Describe(TEXT("Ogg Vorbis"), [this]()
	{
		It(TEXT("puts 6-channel (5 point 1) audio in WAV order"), [this]()
		{
			ExpectWavChannelOrder(Audio::ESoundFileFormat::OGG | Audio::ESoundFileFormat::VORBIS, VorbisFivePointOne);
		});

		It(TEXT("puts 8-channel (7 point 1) audio in WAV order"), [this]()
		{
			ExpectWavChannelOrder(Audio::ESoundFileFormat::OGG | Audio::ESoundFileFormat::VORBIS, VorbisSevenPointOne);
		});
	});

	Describe(TEXT("Ogg Opus"), [this]()
	{
		It(TEXT("puts 6-channel (5 point 1) audio in WAV order"), [this]()
		{
			ExpectWavChannelOrder(Audio::ESoundFileFormat::OGG | Audio::ESoundFileFormat::OPUS, VorbisFivePointOne);
		});

		It(TEXT("puts 8-channel (7 point 1) audio in WAV order"), [this]()
		{
			ExpectWavChannelOrder(Audio::ESoundFileFormat::OGG | Audio::ESoundFileFormat::OPUS, VorbisSevenPointOne);
		});
	});

	Describe(TEXT("FLAC"), [this]()
	{
		It(TEXT("keeps 6-channel audio in stored order"), [this]()
		{
			ExpectWavChannelOrder(Audio::ESoundFileFormat::FLAC | Audio::ESoundFileFormat::PCM_SIGNED_16, WavFivePointOne);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
