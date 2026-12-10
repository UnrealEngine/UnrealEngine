// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"
#include "Factories/Factory.h"
#include "Factories/SoundFactory.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace SoundWaveImportTests
{
	struct FWavSpec
	{
		int32 NumChannels = 2;
		int32 SampleRate = 44100;
		int32 BitsPerSample = 16;
		int32 DurationSeconds = 1;

		int32 NumFrames() const { return SampleRate * DurationSeconds; }
	};

	// Builds an in-memory PCM .wav so the test carries no binary fixture
	TArray<uint8> MakeWav(const FWavSpec& Spec)
	{
		const int32 BytesPerSample = Spec.BitsPerSample / 8;
		const int32 DataSize = Spec.NumFrames() * Spec.NumChannels * BytesPerSample;

		TArray<uint8> Bytes;
		Bytes.Reserve(44 + DataSize);

		auto AppendTag = [&Bytes](const char* Tag) { Bytes.Append(reinterpret_cast<const uint8*>(Tag), 4); };
		auto AppendUInt16 = [&Bytes](uint16 Value)
		{
			Bytes.Add(static_cast<uint8>(Value & 0xFF));
			Bytes.Add(static_cast<uint8>((Value >> 8) & 0xFF));
		};
		auto AppendUInt32 = [&Bytes](uint32 Value)
		{
			Bytes.Add(static_cast<uint8>(Value & 0xFF));
			Bytes.Add(static_cast<uint8>((Value >> 8) & 0xFF));
			Bytes.Add(static_cast<uint8>((Value >> 16) & 0xFF));
			Bytes.Add(static_cast<uint8>((Value >> 24) & 0xFF));
		};

		AppendTag("RIFF");
		AppendUInt32(36 + DataSize);
		AppendTag("WAVE");
		AppendTag("fmt ");
		AppendUInt32(16);
		AppendUInt16(1); // PCM
		AppendUInt16(Spec.NumChannels);
		AppendUInt32(Spec.SampleRate);
		AppendUInt32(Spec.SampleRate * Spec.NumChannels * BytesPerSample);
		AppendUInt16(Spec.NumChannels * BytesPerSample);
		AppendUInt16(Spec.BitsPerSample);
		AppendTag("data");
		AppendUInt32(DataSize);

		const double FullScale = static_cast<double>((1 << (Spec.BitsPerSample - 1)) - 1);
		for (int32 Frame = 0; Frame < Spec.NumFrames(); ++Frame)
		{
			// A different tone per channel so the file is not silent and no two channels are identical
			for (int32 Channel = 0; Channel < Spec.NumChannels; ++Channel)
			{
				const double Value = 0.5 * FMath::Sin(2.0 * UE_DOUBLE_PI * 440.0 * (Channel + 1) * Frame / Spec.SampleRate);
				const int32 Sample = static_cast<int32>(Value * FullScale);
				for (int32 ByteIndex = 0; ByteIndex < BytesPerSample; ++ByteIndex)
				{
					Bytes.Add(static_cast<uint8>((Sample >> (8 * ByteIndex)) & 0xFF));
				}
			}
		}

		return Bytes;
	}
}

// Covers the import steps of QMetry UE-TC-14793 (stereo 16 and 24 bit at 44.1 kHz, 9 seconds), plus mono, 48 kHz, 6 and 8 channel variants.
// Speaker layout assignment for multichannel files is covered by SoundWaveChannelOrderTest.cpp in AudioEditor.
// 16 bit files with a plain PCM header are read natively. 24 bit files are converted to 16 bit PCM by libsndfile first.
TEST_CLASS_WITH_FLAGS(SoundWaveImport, "Audio.SoundWave.Import", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	TStrongObjectPtr<UFactory> Factory;
	TStrongObjectPtr<USoundWave> ImportedSoundWave;

	BEFORE_EACH()
	{
		Factory = TStrongObjectPtr<UFactory>(NewObject<UFactory>(GetTransientPackage(), USoundFactory::StaticClass()));
		ASSERT_THAT(IsNotNull(Factory.Get()));
	}

	AFTER_EACH()
	{
		ImportedSoundWave.Reset();
		Factory.Reset();
	}

	USoundWave* ImportWav(const TArray<uint8>& WavBytes)
	{
		const FString WavPath = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("SoundWaveImportTest-"), TEXT(".wav"));
		if (!FFileHelper::SaveArrayToFile(WavBytes, *WavPath))
		{
			return nullptr;
		}

		const FName Name = MakeUniqueObjectName(GetTransientPackage(), USoundWave::StaticClass(), TEXT("ImportedWav"));
		bool bOperationCanceled = false;
		UObject* Imported = Factory->FactoryCreateFile(USoundWave::StaticClass(), GetTransientPackage(), Name, RF_Public, WavPath, nullptr, GWarn, bOperationCanceled);
		IFileManager::Get().Delete(*WavPath);

		ImportedSoundWave = TStrongObjectPtr<USoundWave>(Cast<USoundWave>(Imported));
		return ImportedSoundWave.Get();
	}

	void ImportAndAssertProperties(const SoundWaveImportTests::FWavSpec& Spec)
	{
		const USoundWave* SoundWave = ImportWav(SoundWaveImportTests::MakeWav(Spec));

		ASSERT_THAT(IsNotNull(SoundWave));
		ASSERT_THAT(AreEqual(Spec.NumChannels, static_cast<int32>(SoundWave->NumChannels)));
		ASSERT_THAT(AreEqual(Spec.SampleRate, static_cast<int32>(SoundWave->GetImportedSampleRate())));
		ASSERT_THAT(IsNear(static_cast<float>(Spec.DurationSeconds), SoundWave->Duration, 0.001f));
		ASSERT_THAT(IsNear(static_cast<float>(Spec.NumFrames()), SoundWave->TotalSamples, 1.0f));
	}

	TEST_METHOD(Stereo16BitWavImportsWithExpectedProperties)
	{
		ImportAndAssertProperties({ 2, 44100, 16, 9 });
	}

	TEST_METHOD(Stereo24BitWavImportsWithExpectedProperties)
	{
		ImportAndAssertProperties({ 2, 44100, 24, 9 });
	}

	TEST_METHOD(Mono16BitWavImportsWithExpectedProperties)
	{
		ImportAndAssertProperties({ 1, 44100, 16, 1 });
	}

	TEST_METHOD(Stereo48kHzWavImportsWithExpectedProperties)
	{
		ImportAndAssertProperties({ 2, 48000, 16, 1 });
	}

	TEST_METHOD(SixChannelWavImportsWithExpectedProperties)
	{
		ImportAndAssertProperties({ 6, 48000, 16, 1 });
	}

	TEST_METHOD(EightChannelWavImportsWithExpectedProperties)
	{
		ImportAndAssertProperties({ 8, 48000, 16, 1 });
	}

	TEST_METHOD(ImportedSoundWaveIsReleasedForGarbageCollection)
	{
		TWeakObjectPtr<USoundWave> WeakSoundWave(ImportWav(SoundWaveImportTests::MakeWav({ 2, 44100, 16, 1 })));
		ASSERT_THAT(IsTrue(WeakSoundWave.IsValid()));

		ImportedSoundWave.Reset();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		ASSERT_THAT(IsFalse(WeakSoundWave.IsValid()));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
