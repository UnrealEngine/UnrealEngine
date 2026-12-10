// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Audio/AudioSpeakers.h"
#include "CQTest.h"
#include "Factories/Factory.h"
#include "Factories/SoundFactory.h"
#include "Misc/Paths.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace SoundWaveImportTests
{
	// The fixtures under Resources/SoundWaveImport were generated with ffmpeg. Source channel N carries a 0.5 amplitude sine at
	// ChannelToneHz[N], so a channel landing on the wrong speaker is detectable after import. Index 3 is the LFE slot in 5.1 and 7.1
	// sources, so it gets a low tone that survives Opus LFE coding.
	constexpr double ChannelToneHz[] = { 200.0, 300.0, 400.0, 50.0, 500.0, 600.0, 700.0, 800.0 };

	inline FString FixturePath(const TCHAR* Format, const TCHAR* FileName)
	{
		return FPaths::Combine(FPaths::EngineDir(), TEXT("Plugins/Tests/AudioCQTests/Resources/SoundWaveImport"), Format, FileName);
	}

	// The speaker order USoundFactory assigns by channel count
	inline TArray<EAudioSpeakers> ImporterSpeakerOrder(int32 NumChannels)
	{
		switch (NumChannels)
		{
		case 1:
			return { SPEAKER_FrontLeft };
		case 2:
			return { SPEAKER_FrontLeft, SPEAKER_FrontRight };
		case 4:
			return { SPEAKER_FrontLeft, SPEAKER_FrontRight, SPEAKER_LeftSurround, SPEAKER_RightSurround };
		case 6:
			return { SPEAKER_FrontLeft, SPEAKER_FrontRight, SPEAKER_FrontCenter, SPEAKER_LowFrequency, SPEAKER_LeftSurround, SPEAKER_RightSurround };
		case 8:
			return { SPEAKER_FrontLeft, SPEAKER_FrontRight, SPEAKER_FrontCenter, SPEAKER_LowFrequency, SPEAKER_LeftSurround, SPEAKER_RightSurround, SPEAKER_LeftBack, SPEAKER_RightBack };
		default:
			return {};
		}
	}

	// Returns the source channel whose tone is strongest on Channel, measured with a Goertzel filter over 100 ms at the middle of the
	// clip. 100 ms holds a whole number of cycles of every tone at the sample rates the fixtures use.
	inline int32 FindSourceChannel(const int16* Samples, int32 NumChannels, int32 NumFrames, int32 SampleRate, int32 Channel)
	{
		const int32 WindowFrames = SampleRate / 10;
		const int32 StartFrame = (NumFrames - WindowFrames) / 2;

		int32 BestSource = INDEX_NONE;
		double BestPower = 0.0;
		for (int32 Source = 0; Source < NumChannels; ++Source)
		{
			const double Coefficient = 2.0 * FMath::Cos(2.0 * UE_DOUBLE_PI * ChannelToneHz[Source] / SampleRate);
			double Previous = 0.0;
			double BeforePrevious = 0.0;
			for (int32 Frame = StartFrame; Frame < StartFrame + WindowFrames; ++Frame)
			{
				const double Current = Samples[Frame * NumChannels + Channel] + Coefficient * Previous - BeforePrevious;
				BeforePrevious = Previous;
				Previous = Current;
			}

			const double Power = Previous * Previous + BeforePrevious * BeforePrevious - Coefficient * Previous * BeforePrevious;
			if (Power > BestPower)
			{
				BestPower = Power;
				BestSource = Source;
			}
		}

		return BestSource;
	}
}

// Shared fixture import and assertions for the per-format SoundWave import tests. Every format other than WAV is decoded by libsndfile
// (Audio::SoundFileUtils::ConvertAudioToWav) into a 16 bit WAV in memory, then goes through the same path as a WAV import.
template<typename Derived, typename AsserterType>
class TSoundWaveImportTestBase : public TTest<Derived, AsserterType>
{
protected:
	using TTest<Derived, AsserterType>::Assert;

	TStrongObjectPtr<UFactory> Factory;
	TStrongObjectPtr<USoundWave> ImportedSoundWave;

	virtual void Setup() override
	{
		Factory = TStrongObjectPtr<UFactory>(NewObject<UFactory>(GetTransientPackage(), USoundFactory::StaticClass()));
		ASSERT_THAT(IsNotNull(Factory.Get()));
	}

	virtual void TearDown() override
	{
		ImportedSoundWave.Reset();
		Factory.Reset();
	}

	USoundWave* Import(const TCHAR* Format, const TCHAR* FileName)
	{
		const FName Name = MakeUniqueObjectName(GetTransientPackage(), USoundWave::StaticClass(), TEXT("ImportedSoundFile"));
		bool bOperationCanceled = false;
		UObject* Imported = Factory->FactoryCreateFile(USoundWave::StaticClass(), GetTransientPackage(), Name, RF_Public, SoundWaveImportTests::FixturePath(Format, FileName), nullptr, GWarn, bOperationCanceled);

		ImportedSoundWave = TStrongObjectPtr<USoundWave>(Cast<USoundWave>(Imported));
		return ImportedSoundWave.Get();
	}

	void ImportAndAssertProperties(const TCHAR* Format, const TCHAR* FileName, int32 NumChannels, int32 SampleRate, int32 NumFrames)
	{
		const USoundWave* SoundWave = Import(Format, FileName);

		ASSERT_THAT(IsNotNull(SoundWave));
		ASSERT_THAT(AreEqual(NumChannels, static_cast<int32>(SoundWave->NumChannels)));
		ASSERT_THAT(AreEqual(SampleRate, static_cast<int32>(SoundWave->GetImportedSampleRate())));
		ASSERT_THAT(IsNear(static_cast<float>(NumFrames), SoundWave->TotalSamples, 1.0f));
		ASSERT_THAT(IsNear(static_cast<float>(NumFrames) / SampleRate, SoundWave->Duration, 0.001f));
	}

	// ExpectedSources[N] is the source channel whose tone should come back on imported channel N
	void ImportAndAssertChannelSources(const TCHAR* Format, const TCHAR* FileName, const TArray<int32>& ExpectedSources)
	{
		const USoundWave* SoundWave = Import(Format, FileName);
		ASSERT_THAT(IsNotNull(SoundWave));

		const int32 NumChannels = ExpectedSources.Num();
		ASSERT_THAT(AreEqual(NumChannels, static_cast<int32>(SoundWave->NumChannels)));

		TArray<uint8> PCMData;
		uint32 SampleRate = 0;
		TArray<EAudioSpeakers> ImportedOrder;
		ASSERT_THAT(IsTrue(SoundWave->GetImportedSoundWaveData(PCMData, SampleRate, ImportedOrder)));

		const TArray<EAudioSpeakers> ExpectedOrder = SoundWaveImportTests::ImporterSpeakerOrder(NumChannels);
		ASSERT_THAT(AreEqual(ExpectedOrder.Num(), ImportedOrder.Num()));
		for (int32 Channel = 0; Channel < ExpectedOrder.Num(); ++Channel)
		{
			ASSERT_THAT(AreEqual(static_cast<int32>(ExpectedOrder[Channel]), static_cast<int32>(ImportedOrder[Channel])));
		}

		const int32 NumFrames = PCMData.Num() / (NumChannels * sizeof(int16));
		ASSERT_THAT(IsTrue(NumFrames >= static_cast<int32>(SampleRate) / 10));
		const int16* Samples = reinterpret_cast<const int16*>(PCMData.GetData());
		for (int32 Channel = 0; Channel < NumChannels; ++Channel)
		{
			ASSERT_THAT(AreEqual(ExpectedSources[Channel], SoundWaveImportTests::FindSourceChannel(Samples, NumChannels, NumFrames, SampleRate, Channel)));
		}
	}

	// A file whose header promises more audio than it holds. Imports whatever decodes, so the result is shorter than the full clip.
	void ImportAndAssertShorterThan(const TCHAR* Format, const TCHAR* FileName, int32 FullNumFrames)
	{
		const USoundWave* SoundWave = Import(Format, FileName);

		ASSERT_THAT(IsNotNull(SoundWave));
		ASSERT_THAT(IsTrue(SoundWave->TotalSamples > 0));
		ASSERT_THAT(IsTrue(SoundWave->TotalSamples < FullNumFrames));
	}

	void ImportAndAssertFails(const TCHAR* Format, const TCHAR* FileName, const TCHAR* ExpectedCause)
	{
		Assert.ExpectError(ExpectedCause);
		Assert.ExpectError(TEXT("Failed to import sound wave"));

		ASSERT_THAT(IsNull(Import(Format, FileName)));
	}
};

#define SOUND_WAVE_IMPORT_TEST(_ClassName) TEST_CLASS_WITH_BASE_AND_FLAGS(_ClassName, "Audio.SoundWave.Import", TSoundWaveImportTestBase, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
