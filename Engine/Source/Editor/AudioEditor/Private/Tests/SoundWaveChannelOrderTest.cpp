// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Audio.h"
#include "AudioEditorModule.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "Serialization/BulkData.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"

// Pins down where today's importer puts each WAV channel and the order the cook interleaves them in, so the planned
// channel-order changes can show exactly what they change.
BEGIN_DEFINE_SPEC(
	FSoundWaveChannelOrderSpec,
	TEXT("Audio.Editor.SoundWaveChannelOrder"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	static constexpr int32 SampleRate = 48000;
	static constexpr int32 NumFrames = 4800;

	// WAVEFORMATEXTENSIBLE dwChannelMask values.
	static constexpr uint32 MaskQuad = 0x33;			// FL FR BL BR
	static constexpr uint32 Mask5Point1Back = 0x3F;	// FL FR FC LFE BL BR
	static constexpr uint32 Mask5Point1Side = 0x60F;	// FL FR FC LFE SL SR
	static constexpr uint32 Mask7Point1 = 0x63F;		// FL FR FC LFE BL BR SL SR
	static constexpr uint32 MaskStereo = 0x3;			// FL FR

	TArray<FString> TempFiles;
	TOptional<FString> PreviousUseChannelMask;
	TArray<TWeakObjectPtr<USoundWave>> Created;

	// Every frame of file channel N holds (N + 1) * 1000, so a sample identifies the channel it came from.
	static int16 ChannelValue(int32 FileChannel)
	{
		return static_cast<int16>((FileChannel + 1) * 1000);
	}

	static void AppendBytes(TArray<uint8>& Out, const void* Data, int32 NumBytes)
	{
		Out.Append(static_cast<const uint8*>(Data), NumBytes);
	}

	template<typename T>
	static void Append(TArray<uint8>& Out, T Value)
	{
		AppendBytes(Out, &Value, sizeof(T));
	}

	// 24-bit samples hold the same values shifted up, so the importer's conversion to 16-bit gives them back exactly.
	static TArray<uint8> MakeExtensibleWave(int32 NumChannels, uint32 ChannelMask, int32 BitsPerSample = 16)
	{
		const int32 BytesPerSample = BitsPerSample / 8;
		const uint32 DataSize = NumFrames * NumChannels * BytesPerSample;
		const uint16 BlockAlign = static_cast<uint16>(NumChannels * BytesPerSample);

		TArray<uint8> Wave;
		AppendBytes(Wave, "RIFF", 4);
		Append<uint32>(Wave, 4 + (8 + 40) + (8 + DataSize));
		AppendBytes(Wave, "WAVE", 4);

		AppendBytes(Wave, "fmt ", 4);
		Append<uint32>(Wave, 40);
		Append<uint16>(Wave, 0xFFFE);
		Append<uint16>(Wave, static_cast<uint16>(NumChannels));
		Append<uint32>(Wave, SampleRate);
		Append<uint32>(Wave, SampleRate * BlockAlign);
		Append<uint16>(Wave, BlockAlign);
		Append<uint16>(Wave, static_cast<uint16>(BitsPerSample));
		Append<uint16>(Wave, 22);
		Append<uint16>(Wave, static_cast<uint16>(BitsPerSample));
		Append<uint32>(Wave, ChannelMask);
		// KSDATAFORMAT_SUBTYPE_PCM
		static constexpr uint8 PcmSubformat[16] = { 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 };
		AppendBytes(Wave, PcmSubformat, sizeof(PcmSubformat));

		AppendBytes(Wave, "data", 4);
		Append<uint32>(Wave, DataSize);
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				if (BitsPerSample == 24)
				{
					const int32 Sample = static_cast<int32>(ChannelValue(Channel)) << 8;
					AppendBytes(Wave, &Sample, 3);
				}
				else
				{
					Append<int16>(Wave, ChannelValue(Channel));
				}
			}
		}
		return Wave;
	}

	// NameSuffix "_ambix" makes the importer treat the file as ambisonic.
	USoundWave* Import(int32 NumChannels, uint32 ChannelMask, int32 BitsPerSample = 16, const TCHAR* NameSuffix = TEXT(""))
	{
		return ImportAs(FString::Printf(TEXT("SW_ChannelOrder_%s%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short), NameSuffix), NumChannels, ChannelMask, BitsPerSample);
	}

	// Importing under an existing wave's name reimports into it.
	USoundWave* ImportAs(const FString& Name, int32 NumChannels, uint32 ChannelMask, int32 BitsPerSample = 16)
	{
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / Name + TEXT(".wav"));
		if (!TestTrue(TEXT("Wrote test wave"), FFileHelper::SaveArrayToFile(MakeExtensibleWave(NumChannels, ChannelMask, BitsPerSample), *File)))
		{
			return nullptr;
		}
		TempFiles.Add(File);

		UPackage* Package = CreatePackage(*(FString(TEXT("/Game/SoundWaveChannelOrderSpec/")) + Name));
		USoundWave* Wave = FModuleManager::LoadModuleChecked<IAudioEditorModule>("AudioEditor").ImportSoundWave(Package, Name, File);
		Created.AddUnique(Wave);
		TestNotNull(TEXT("Imported wave"), Wave);
		return Wave;
	}

	// Expects the imported slots, in speaker order, and the file channel stored in each.
	void ExpectImportedSlots(const USoundWave& Wave, const TArray<EAudioSpeakers>& ExpectedSlots, const TArray<int32>& ExpectedFileChannels)
	{
		TArray<uint8> Pcm;
		uint32 OutSampleRate = 0;
		TArray<EAudioSpeakers> Slots;
		if (!TestTrue(TEXT("Read imported data"), Wave.GetImportedSoundWaveData(Pcm, OutSampleRate, Slots)))
		{
			return;
		}

		auto ToString = [](const TArray<EAudioSpeakers>& InSlots)
		{
			return FString::JoinBy(InSlots, TEXT(" "), [](EAudioSpeakers Slot) { return FString::FromInt(Slot); });
		};
		TestTrue(FString::Printf(TEXT("Imported slots [%s] are [%s]"), *ToString(Slots), *ToString(ExpectedSlots)), Slots == ExpectedSlots);
		const int16* Frame = reinterpret_cast<const int16*>(Pcm.GetData()) + (NumFrames / 2) * Slots.Num();
		for (int32 Index = 0; Index < FMath::Min(Slots.Num(), ExpectedFileChannels.Num()); ++Index)
		{
			TestEqual(FString::Printf(TEXT("Slot %d holds file channel"), Index), static_cast<int32>(Frame[Index]), static_cast<int32>(ChannelValue(ExpectedFileChannels[Index])));
		}
	}

	// Expects the cooked PCM's interleave order, as file channels.
	void ExpectCookedOrder(USoundWave& Wave, const TArray<int32>& ExpectedFileChannels)
	{
		// The wave's compression type picks the encoder, whatever format is asked for.
		Wave.LoadingBehavior = ESoundWaveLoadingBehavior::ForceInline;
		Wave.SetSoundAssetCompressionType(ESoundAssetCompressionType::PCM);
		FByteBulkData* Cooked = Wave.GetCompressedData(TEXT("PCM"));
		if (Cooked == nullptr || Cooked->GetBulkDataSize() == 0)
		{
			AddError(TEXT("The wave cooked to no PCM data"));
			return;
		}

		const uint8* CookedData = static_cast<const uint8*>(Cooked->LockReadOnly());
		FWaveModInfo Info;
		if (TestTrue(TEXT("Cooked PCM is a wave file"), Info.ReadWaveInfo(CookedData, static_cast<int32>(Cooked->GetBulkDataSize()))))
		{
			const int32 NumChannels = *Info.pChannels;
			TestEqual(TEXT("Cooked channels"), NumChannels, ExpectedFileChannels.Num());
			const int16* Frame = reinterpret_cast<const int16*>(Info.SampleDataStart) + (NumFrames / 2) * NumChannels;
			for (int32 Index = 0; Index < FMath::Min(NumChannels, ExpectedFileChannels.Num()); ++Index)
			{
				TestEqual(FString::Printf(TEXT("Cooked channel %d holds file channel"), Index), static_cast<int32>(Frame[Index]), static_cast<int32>(ChannelValue(ExpectedFileChannels[Index])));
			}
		}
		Cooked->Unlock();
	}

	// Remembers the value it replaces, so AfterEach can put it back.
	void SetUseChannelMask(bool bUseChannelMask)
	{
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.Import.UseChannelMask"));
		if (!TestNotNull(TEXT("au.Import.UseChannelMask exists"), CVar))
		{
			return;
		}
		if (!PreviousUseChannelMask.IsSet())
		{
			PreviousUseChannelMask = CVar->GetString();
		}
		CVar->Set(bUseChannelMask, ECVF_SetByCode);
	}

	// Expects GetChannelIds, and whether the importer recorded them rather than the wave deriving them.
	void ExpectChannelIds(const USoundWave& Wave, const TArray<const TCHAR*>& ExpectedNames, bool bExpectRecorded)
	{
		TArray<FName> ExpectedIds;
		for (const TCHAR* ExpectedName : ExpectedNames)
		{
			ExpectedIds.Emplace(ExpectedName);
		}

		auto ToString = [](const TArray<FName>& InIds)
		{
			return FString::JoinBy(InIds, TEXT(" "), [](FName Id) { return Id.ToString(); });
		};
		const TArray<FName> ChannelIds = Wave.GetChannelIds();
		TestTrue(FString::Printf(TEXT("Channel ids [%s] are [%s]"), *ToString(ChannelIds), *ToString(ExpectedIds)), ChannelIds == ExpectedIds);
		TestEqual(TEXT("Recorded channel ids"), Wave.ChannelIds.Num(), bExpectRecorded ? ExpectedIds.Num() : 0);
	}

	TArray<uint8> CookPcm(USoundWave& Wave)
	{
		Wave.LoadingBehavior = ESoundWaveLoadingBehavior::ForceInline;
		Wave.SetSoundAssetCompressionType(ESoundAssetCompressionType::PCM);
		TArray<uint8> Bytes;
		if (FByteBulkData* Cooked = Wave.GetCompressedData(TEXT("PCM")); Cooked && Cooked->GetBulkDataSize() > 0)
		{
			Bytes.Append(static_cast<const uint8*>(Cooked->LockReadOnly()), static_cast<int32>(Cooked->GetBulkDataSize()));
			Cooked->Unlock();
		}
		return Bytes;
	}

END_DEFINE_SPEC(FSoundWaveChannelOrderSpec)

void FSoundWaveChannelOrderSpec::Define()
{
	AfterEach([this]()
	{
		if (PreviousUseChannelMask.IsSet())
		{
			IConsoleManager::Get().FindConsoleVariable(TEXT("au.Import.UseChannelMask"))->Set(**PreviousUseChannelMask, ECVF_SetByCode);
			PreviousUseChannelMask.Reset();
		}

		TArray<UObject*> ToDelete;
		for (const TWeakObjectPtr<USoundWave>& Wave : Created)
		{
			if (Wave.IsValid())
			{
				ToDelete.Add(Wave.Get());
			}
		}
		ObjectTools::ForceDeleteObjects(ToDelete, false /* bShowConfirmation */);
		Created.Reset();

		for (const FString& File : TempFiles)
		{
			IFileManager::Get().Delete(*File);
		}
		TempFiles.Reset();
	});

	Describe(TEXT("Import"), [this]()
	{
		It(TEXT("puts quad back channels in the surround slots"), [this]()
		{
			if (USoundWave* Wave = Import(4, MaskQuad))
			{
				ExpectImportedSlots(*Wave, { SPEAKER_FrontLeft, SPEAKER_FrontRight, SPEAKER_LeftSurround, SPEAKER_RightSurround }, { 0, 1, 2, 3 });
			}
		});

		It(TEXT("puts six-channel back pair in the surround slots"), [this]()
		{
			if (USoundWave* Wave = Import(6, Mask5Point1Back))
			{
				ExpectImportedSlots(*Wave, { SPEAKER_FrontLeft, SPEAKER_FrontRight, SPEAKER_FrontCenter, SPEAKER_LowFrequency, SPEAKER_LeftSurround, SPEAKER_RightSurround }, { 0, 1, 2, 3, 4, 5 });
			}
		});

		It(TEXT("ignores the channel mask, so six-channel side pair lands in the same slots"), [this]()
		{
			if (USoundWave* Wave = Import(6, Mask5Point1Side))
			{
				ExpectImportedSlots(*Wave, { SPEAKER_FrontLeft, SPEAKER_FrontRight, SPEAKER_FrontCenter, SPEAKER_LowFrequency, SPEAKER_LeftSurround, SPEAKER_RightSurround }, { 0, 1, 2, 3, 4, 5 });
			}
		});

		It(TEXT("puts eight-channel back pair in the surround slots and side pair in the back slots"), [this]()
		{
			if (USoundWave* Wave = Import(8, Mask7Point1))
			{
				ExpectImportedSlots(
					*Wave,
					{ SPEAKER_FrontLeft, SPEAKER_FrontRight, SPEAKER_FrontCenter, SPEAKER_LowFrequency, SPEAKER_LeftSurround, SPEAKER_RightSurround, SPEAKER_LeftBack, SPEAKER_RightBack },
					{ 0, 1, 2, 3, 4, 5, 6, 7 });
			}
		});
	});

	Describe(TEXT("Cook"), [this]()
	{
		It(TEXT("interleaves quad in file order"), [this]()
		{
			if (USoundWave* Wave = Import(4, MaskQuad))
			{
				ExpectCookedOrder(*Wave, { 0, 1, 2, 3 });
			}
		});

		It(TEXT("interleaves six channels in file order"), [this]()
		{
			if (USoundWave* Wave = Import(6, Mask5Point1Back))
			{
				ExpectCookedOrder(*Wave, { 0, 1, 2, 3, 4, 5 });
			}
		});

		It(TEXT("interleaves eight channels in file order"), [this]()
		{
			if (USoundWave* Wave = Import(8, Mask7Point1))
			{
				ExpectCookedOrder(*Wave, { 0, 1, 2, 3, 4, 5, 6, 7 });
			}
		});

		It(TEXT("cooks the same bytes whether the channel mask cvar is on or off"), [this]()
		{
			SetUseChannelMask(false);
			USoundWave* WaveWithoutIds = Import(6, Mask5Point1Side);
			SetUseChannelMask(true);
			USoundWave* WaveWithIds = Import(6, Mask5Point1Side);
			if (WaveWithoutIds && WaveWithIds)
			{
				TestEqual(TEXT("Recorded channel ids"), WaveWithIds->ChannelIds.Num(), 6);
				const TArray<uint8> CookedWithoutIds = CookPcm(*WaveWithoutIds);
				TestTrue(TEXT("Cooked some PCM"), CookedWithoutIds.Num() > 0);
				TestTrue(TEXT("Cooked bytes match"), CookPcm(*WaveWithIds) == CookedWithoutIds);
				ExpectCookedOrder(*WaveWithIds, { 0, 1, 2, 3, 4, 5 });
			}
		});
	});

	Describe(TEXT("ChannelIds"), [this]()
	{
		It(TEXT("derive the default WAV layout when the importer records none"), [this]()
		{
			SetUseChannelMask(false);
			if (USoundWave* Wave = Import(4, MaskQuad))
			{
				ExpectChannelIds(*Wave, { TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("BackLeft"), TEXT("BackRight") }, false);
			}
			if (USoundWave* Wave = Import(6, Mask5Point1Side))
			{
				ExpectChannelIds(*Wave, { TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("FrontCenter"), TEXT("LowFrequency"), TEXT("BackLeft"), TEXT("BackRight") }, false);
			}
			if (USoundWave* Wave = Import(8, Mask7Point1))
			{
				ExpectChannelIds(
					*Wave,
					{ TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("FrontCenter"), TEXT("LowFrequency"), TEXT("BackLeft"), TEXT("BackRight"), TEXT("SideLeft"), TEXT("SideRight") },
					false);
			}
		});

		It(TEXT("record the file's channel mask when the channel mask cvar is on"), [this]()
		{
			SetUseChannelMask(true);
			if (USoundWave* Wave = Import(2, MaskStereo))
			{
				ExpectChannelIds(*Wave, { TEXT("FrontLeft"), TEXT("FrontRight") }, true);
			}
			if (USoundWave* Wave = Import(6, Mask5Point1Side))
			{
				ExpectChannelIds(*Wave, { TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("FrontCenter"), TEXT("LowFrequency"), TEXT("SideLeft"), TEXT("SideRight") }, true);
			}
			if (USoundWave* Wave = Import(8, Mask7Point1))
			{
				ExpectChannelIds(
					*Wave,
					{ TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("FrontCenter"), TEXT("LowFrequency"), TEXT("BackLeft"), TEXT("BackRight"), TEXT("SideLeft"), TEXT("SideRight") },
					true);
			}
		});

		It(TEXT("keep the file's channel mask through the conversion from 24-bit"), [this]()
		{
			SetUseChannelMask(true);
			if (USoundWave* Wave = Import(6, Mask5Point1Side, 24))
			{
				ExpectChannelIds(*Wave, { TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("FrontCenter"), TEXT("LowFrequency"), TEXT("SideLeft"), TEXT("SideRight") }, true);
			}
		});

		It(TEXT("record none for a mask that doesn't name one known speaker per channel"), [this]()
		{
			SetUseChannelMask(true);
			AddExpectedMessage(TEXT("ignoring channel mask"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
			if (USoundWave* Wave = Import(6, MaskQuad))
			{
				ExpectChannelIds(*Wave, { TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("FrontCenter"), TEXT("LowFrequency"), TEXT("BackLeft"), TEXT("BackRight") }, false);
			}
			// Bit 18 is past the last speaker the mixer names.
			if (USoundWave* Wave = Import(6, 0x4001F))
			{
				ExpectChannelIds(*Wave, { TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("FrontCenter"), TEXT("LowFrequency"), TEXT("BackLeft"), TEXT("BackRight") }, false);
			}
		});

		It(TEXT("clear recorded ids when reimported with the channel mask cvar off"), [this]()
		{
			const FString Name = FString::Printf(TEXT("SW_ChannelOrder_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
			SetUseChannelMask(true);
			USoundWave* Wave = ImportAs(Name, 6, Mask5Point1Side);
			SetUseChannelMask(false);
			USoundWave* Reimported = ImportAs(Name, 2, MaskStereo);
			if (Wave && Reimported)
			{
				TestTrue(TEXT("Reimported into the same wave"), Reimported == Wave);
				ExpectChannelIds(*Reimported, { TEXT("FrontLeft"), TEXT("FrontRight") }, false);
			}
		});

		It(TEXT("give an ambisonic wave none"), [this]()
		{
			SetUseChannelMask(true);
			if (USoundWave* Wave = Import(4, MaskQuad, 16, TEXT("_ambix")))
			{
				TestTrue(TEXT("Imported as ambisonic"), Wave->bIsAmbisonics);
				ExpectChannelIds(*Wave, {}, false);
			}
		});

		It(TEXT("give none once a wave is marked ambisonic after import"), [this]()
		{
			SetUseChannelMask(true);
			if (USoundWave* Wave = Import(4, MaskQuad))
			{
				Wave->bIsAmbisonics = true;
				TestTrue(TEXT("No channel ids"), Wave->GetChannelIds().IsEmpty());
			}
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
