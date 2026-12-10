// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetExportTask.h"
#include "Audio.h"
#include "AudioEditorModule.h"
#include "Exporters/Exporter.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"

BEGIN_DEFINE_SPEC(
	FSoundWaveExportSpec,
	TEXT("Audio.Editor.SoundWaveExport"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	static constexpr int32 SampleRate = 48000;
	static constexpr int32 NumFrames = 4800;

	// WAVE_FORMAT_EXTENSIBLE dwChannelMask values.
	static constexpr uint32 MaskQuad = 0x33;			// FL FR BL BR
	static constexpr uint32 Mask5Point1Back = 0x3F;	// FL FR FC LFE BL BR
	static constexpr uint32 Mask5Point1Side = 0x60F;	// FL FR FC LFE SL SR
	static constexpr uint32 Mask7Point1 = 0x63F;		// FL FR FC LFE BL BR SL SR

	TArray<FString> TempFiles;
	TArray<TWeakObjectPtr<USoundWave>> Created;
	TMap<FString, FString> PreviousCVarValues;

	// Identifies both the file channel and the frame, so a sample shows where it came from.
	static int16 SampleValue(int32 FileChannel, int32 Frame)
	{
		return static_cast<int16>((FileChannel + 1) * 1000 + Frame % 100);
	}

	static TArray<int16> MakeInterleavedPcm(int32 NumChannels)
	{
		TArray<int16> Pcm;
		Pcm.Reserve(NumFrames * NumChannels);
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				Pcm.Add(SampleValue(Channel, Frame));
			}
		}
		return Pcm;
	}

	// Remembers the value it replaces, so AfterEach can put it back.
	void SetCVar(const TCHAR* Name, bool bValue)
	{
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name);
		if (!TestNotNull(FString::Printf(TEXT("%s exists"), Name), CVar))
		{
			return;
		}
		if (!PreviousCVarValues.Contains(Name))
		{
			PreviousCVarValues.Add(Name, CVar->GetString());
		}
		CVar->Set(bValue, ECVF_SetByCode);
	}

	static FString TempPath(const TCHAR* Folder, const FString& Name)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / Folder / Name + TEXT(".wav"));
	}

	USoundWave* ImportFile(const FString& Name, const FString& File)
	{
		UPackage* Package = CreatePackage(*(FString(TEXT("/Game/SoundWaveExportSpec/")) + Name));
		USoundWave* Wave = FModuleManager::LoadModuleChecked<IAudioEditorModule>("AudioEditor").ImportSoundWave(Package, Name, File);
		Created.AddUnique(Wave);
		TestNotNull(TEXT("Imported wave"), Wave);
		return Wave;
	}

	// NameSuffix "_ambix" or "_fuma" makes the importer treat the file as ambisonic.
	USoundWave* Import(int32 NumChannels, uint32 ChannelMask, const TCHAR* NameSuffix = TEXT(""))
	{
		const FString Name = FString::Printf(TEXT("SW_Export_%s%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short), NameSuffix);
		const FString File = TempPath(TEXT("Source"), Name);
		const TArray<int16> Pcm = MakeInterleavedPcm(NumChannels);
		TArray<uint8> WaveFile;
		SerializeWaveFileExtensible(WaveFile, reinterpret_cast<const uint8*>(Pcm.GetData()), Pcm.Num() * sizeof(int16), NumChannels, SampleRate, ChannelMask);
		if (!TestTrue(TEXT("Wrote test wave"), FFileHelper::SaveArrayToFile(WaveFile, *File)))
		{
			return nullptr;
		}
		TempFiles.Add(File);
		return ImportFile(Name, File);
	}

	// Exports through the asset export task, as scripts do. Returns the path it was asked to write.
	FString Export(USoundWave& Wave, const FString& Name, TArray<FString>* OutErrors = nullptr)
	{
		const FString File = TempPath(TEXT("Exported"), Name);
		TempFiles.Add(File);

		UAssetExportTask* Task = NewObject<UAssetExportTask>();
		Task->Object = &Wave;
		Task->Filename = File;
		Task->bAutomated = true;
		Task->bPrompt = false;
		Task->bReplaceIdentical = true;
		UExporter::RunAssetExportTask(Task);
		if (OutErrors)
		{
			*OutErrors = Task->Errors;
		}
		else
		{
			TestTrue(TEXT("Export task reported no errors"), Task->Errors.IsEmpty());
		}
		return File;
	}

	FString Export(USoundWave& Wave)
	{
		return Export(Wave, Wave.GetName());
	}

	// Expects File to be one interleaved WAV holding ExpectedFileChannels in order, with ExpectedMask.
	void ExpectInterleavedFile(const FString& File, const TArray<int32>& ExpectedFileChannels, uint32 ExpectedMask)
	{
		TArray<uint8> Bytes;
		if (!TestTrue(TEXT("Exported file exists"), FFileHelper::LoadFileToArray(Bytes, *File)))
		{
			return;
		}

		FWaveModInfo Info;
		if (!TestTrue(TEXT("Exported file is a wave file"), Info.ReadWaveInfo(Bytes.GetData(), Bytes.Num())))
		{
			return;
		}
		const int32 NumChannels = *Info.pChannels;
		TestEqual(TEXT("Exported channels"), NumChannels, ExpectedFileChannels.Num());
		TestEqual(TEXT("Exported channel mask"), Info.ChannelMask.Get(0), ExpectedMask);
		if (!TestEqual(TEXT("Exported frames"), static_cast<int32>(Info.SampleDataSize / (sizeof(int16) * FMath::Max(NumChannels, 1))), NumFrames))
		{
			return;
		}

		const int16* Samples = reinterpret_cast<const int16*>(Info.SampleDataStart);
		for (const int32 Frame : { 0, NumFrames / 2 + 7, NumFrames - 1 })
		{
			for (int32 Index = 0; Index < FMath::Min(NumChannels, ExpectedFileChannels.Num()); ++Index)
			{
				TestEqual(
					FString::Printf(TEXT("Exported channel %d, frame %d"), Index, Frame),
					static_cast<int32>(Samples[Frame * NumChannels + Index]),
					static_cast<int32>(SampleValue(ExpectedFileChannels[Index], Frame)));
			}
		}
	}

	FString LegacyStemPath(const FString& File, const TCHAR* Suffix) const
	{
		return FPaths::GetBaseFilename(File, false) + Suffix + TEXT(".WAV");
	}

	// Expects the legacy mono file with Suffix to hold ExpectedFileChannel.
	void ExpectLegacyStem(const FString& File, const TCHAR* Suffix, int32 ExpectedFileChannel)
	{
		const FString Stem = LegacyStemPath(File, Suffix);
		TempFiles.Add(Stem);

		TArray<uint8> Bytes;
		if (!TestTrue(FString::Printf(TEXT("Stem %s exists"), Suffix), FFileHelper::LoadFileToArray(Bytes, *Stem)))
		{
			return;
		}
		FWaveModInfo Info;
		if (TestTrue(FString::Printf(TEXT("Stem %s is a wave file"), Suffix), Info.ReadWaveInfo(Bytes.GetData(), Bytes.Num())))
		{
			TestEqual(FString::Printf(TEXT("Stem %s channels"), Suffix), static_cast<int32>(*Info.pChannels), 1);
			if (!TestEqual(FString::Printf(TEXT("Stem %s frames"), Suffix), static_cast<int32>(Info.SampleDataSize / sizeof(int16)), NumFrames))
			{
				return;
			}
			const int16* Samples = reinterpret_cast<const int16*>(Info.SampleDataStart);
			const int32 Frame = NumFrames / 2 + 7;
			TestEqual(FString::Printf(TEXT("Stem %s holds file channel"), Suffix), static_cast<int32>(Samples[Frame]), static_cast<int32>(SampleValue(ExpectedFileChannel, Frame)));
		}
	}

	// Exports Wave, imports the result as a new wave and expects the same PCM back.
	void ExpectRoundTrip(USoundWave& Wave, const FString& ExportName, const FString& ExpectedFileName, bool bExpectAmbisonics)
	{
		const FString File = Export(Wave, ExportName);
		const FString ExpectedFile = TempPath(TEXT("Exported"), ExpectedFileName);
		TempFiles.Add(ExpectedFile);
		if (!TestTrue(FString::Printf(TEXT("Exported as %s"), *ExpectedFileName), FPaths::FileExists(ExpectedFile)))
		{
			return;
		}
		if (ExpectedFile != File)
		{
			TestFalse(TEXT("Nothing written under the requested name"), FPaths::FileExists(File));
		}

		USoundWave* Reimported = ImportFile(TEXT("RT_") + ExpectedFileName, ExpectedFile);
		if (!Reimported)
		{
			return;
		}
		TestEqual(TEXT("Reimported channels"), Reimported->NumChannels, Wave.NumChannels);
		TestEqual(TEXT("Reimported as ambisonic"), Reimported->bIsAmbisonics, bExpectAmbisonics);

		TArray<uint8> OriginalPcm;
		TArray<uint8> ReimportedPcm;
		uint32 OriginalSampleRate = 0;
		uint32 ReimportedSampleRate = 0;
		uint16 OriginalChannels = 0;
		uint16 ReimportedChannels = 0;
		TestTrue(TEXT("Read original data"), Wave.GetImportedSoundWaveData(OriginalPcm, OriginalSampleRate, OriginalChannels));
		TestTrue(TEXT("Read reimported data"), Reimported->GetImportedSoundWaveData(ReimportedPcm, ReimportedSampleRate, ReimportedChannels));
		TestEqual(TEXT("Sample rate"), ReimportedSampleRate, OriginalSampleRate);
		TestTrue(TEXT("Reimported PCM matches"), ReimportedPcm == OriginalPcm);
	}

	// Sets recorded ids by hand, standing in for ones that can't form a WAV mask.
	static void SetChannelIds(USoundWave& Wave, const TArray<const TCHAR*>& Names)
	{
		Wave.ChannelIds.Reset();
		for (const TCHAR* Name : Names)
		{
			Wave.ChannelIds.Emplace(Name);
		}
	}

END_DEFINE_SPEC(FSoundWaveExportSpec)

void FSoundWaveExportSpec::Define()
{
	BeforeEach([this]()
	{
		SetCVar(TEXT("au.Export.LegacySurroundStems"), false);
		SetCVar(TEXT("au.Import.UseChannelMask"), false);
	});

	AfterEach([this]()
	{
		for (const TPair<FString, FString>& Previous : PreviousCVarValues)
		{
			IConsoleManager::Get().FindConsoleVariable(*Previous.Key)->Set(*Previous.Value, ECVF_SetByCode);
		}
		PreviousCVarValues.Reset();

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

	Describe(TEXT("SerializeWaveFile"), [this]()
	{
		It(TEXT("writes the extensible header other tools read"), [this]()
		{
			const int16 Pcm[6] = { 1, 2, 3, 4, 5, 6 };
			TArray<uint8> WaveFile;
			SerializeWaveFileExtensible(WaveFile, reinterpret_cast<const uint8*>(Pcm), sizeof(Pcm), 6, SampleRate, Mask5Point1Side);

			const uint8 ExpectedHeader[68] =
			{
				'R', 'I', 'F', 'F', 72, 0, 0, 0, 'W', 'A', 'V', 'E',
				'f', 'm', 't', ' ', 40, 0, 0, 0,
				0xFE, 0xFF,				// WAVE_FORMAT_EXTENSIBLE
				6, 0,					// channels
				0x80, 0xBB, 0, 0,		// 48000 Hz
				0x00, 0xCA, 0x08, 0,	// 576000 bytes per second
				12, 0,					// block align
				16, 0,					// bits per sample
				22, 0,					// cbSize
				16, 0,					// valid bits per sample
				0x0F, 0x06, 0, 0,		// channel mask
				0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
				'd', 'a', 't', 'a', 12, 0, 0, 0
			};
			if (TestEqual(TEXT("File size"), WaveFile.Num(), static_cast<int32>(sizeof(ExpectedHeader) + sizeof(Pcm))))
			{
				TestTrue(TEXT("Header bytes"), FMemory::Memcmp(WaveFile.GetData(), ExpectedHeader, sizeof(ExpectedHeader)) == 0);
				TestTrue(TEXT("Sample bytes"), FMemory::Memcmp(WaveFile.GetData() + sizeof(ExpectedHeader), Pcm, sizeof(Pcm)) == 0);
			}
		});

		It(TEXT("writes the plain PCM header without a mask"), [this]()
		{
			const int16 Pcm[4] = { 1, 2, 3, 4 };
			TArray<uint8> WaveFile;
			SerializeWaveFile(WaveFile, reinterpret_cast<const uint8*>(Pcm), sizeof(Pcm), 2, SampleRate);

			const uint8 ExpectedHeader[44] =
			{
				'R', 'I', 'F', 'F', 44, 0, 0, 0, 'W', 'A', 'V', 'E',
				'f', 'm', 't', ' ', 16, 0, 0, 0,
				1, 0,					// WAVE_FORMAT_PCM
				2, 0,					// channels
				0x80, 0xBB, 0, 0,		// 48000 Hz
				0x00, 0xEE, 0x02, 0,	// 192000 bytes per second
				4, 0,					// block align
				16, 0,					// bits per sample
				'd', 'a', 't', 'a', 8, 0, 0, 0
			};
			if (TestEqual(TEXT("File size"), WaveFile.Num(), static_cast<int32>(sizeof(ExpectedHeader) + sizeof(Pcm))))
			{
				TestTrue(TEXT("Header bytes"), FMemory::Memcmp(WaveFile.GetData(), ExpectedHeader, sizeof(ExpectedHeader)) == 0);
				TestTrue(TEXT("Sample bytes"), FMemory::Memcmp(WaveFile.GetData() + sizeof(ExpectedHeader), Pcm, sizeof(Pcm)) == 0);
			}
		});
	});

	Describe(TEXT("Interleaved"), [this]()
	{
		It(TEXT("writes quad as one file in file order with its default mask"), [this]()
		{
			if (USoundWave* Wave = Import(4, MaskQuad))
			{
				const FString File = Export(*Wave);
				ExpectInterleavedFile(File, { 0, 1, 2, 3 }, MaskQuad);
				TestFalse(TEXT("No legacy stem written"), FPaths::FileExists(LegacyStemPath(File, TEXT("_fl"))));
			}
		});

		It(TEXT("writes six channels as one file in file order with its default mask"), [this]()
		{
			if (USoundWave* Wave = Import(6, Mask5Point1Back))
			{
				ExpectInterleavedFile(Export(*Wave), { 0, 1, 2, 3, 4, 5 }, Mask5Point1Back);
			}
		});

		It(TEXT("writes eight channels as one file in file order with its default mask"), [this]()
		{
			if (USoundWave* Wave = Import(8, Mask7Point1))
			{
				ExpectInterleavedFile(Export(*Wave), { 0, 1, 2, 3, 4, 5, 6, 7 }, Mask7Point1);
			}
		});

		It(TEXT("writes the mask the importer recorded"), [this]()
		{
			SetCVar(TEXT("au.Import.UseChannelMask"), true);
			if (USoundWave* Wave = Import(6, Mask5Point1Side))
			{
				ExpectInterleavedFile(Export(*Wave), { 0, 1, 2, 3, 4, 5 }, Mask5Point1Side);
			}
		});

		It(TEXT("writes no mask for ids that can't form one"), [this]()
		{
			if (USoundWave* Wave = Import(4, MaskQuad))
			{
				SetChannelIds(*Wave, { TEXT("FrontRight"), TEXT("FrontLeft"), TEXT("BackLeft"), TEXT("BackRight") });
				ExpectInterleavedFile(Export(*Wave, Wave->GetName() + TEXT("_OutOfOrder")), { 0, 1, 2, 3 }, 0);
				SetChannelIds(*Wave, { TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("NotASpeaker"), TEXT("BackRight") });
				ExpectInterleavedFile(Export(*Wave, Wave->GetName() + TEXT("_Unknown")), { 0, 1, 2, 3 }, 0);
				SetChannelIds(*Wave, { TEXT("FrontLeft"), TEXT("FrontRight") });
				ExpectInterleavedFile(Export(*Wave, Wave->GetName() + TEXT("_TooFew")), { 0, 1, 2, 3 }, 0);
			}
		});

		It(TEXT("reports a channel it can't read to the export task and writes nothing"), [this]()
		{
			if (USoundWave* Wave = Import(4, MaskQuad))
			{
				Wave->ChannelSizes[0] = 8;
				AddExpectedMessage(TEXT("isn't readable 16-bit mono PCM"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
				// The payload read logs its own error for the bad slot, once per copy it makes.
				AddExpectedMessage(TEXT("failed to parse channel 0 as a wave"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);
				TArray<FString> Errors;
				const FString File = Export(*Wave, Wave->GetName(), &Errors);
				TestEqual(TEXT("Export task errors"), Errors.Num(), 1);
				TestFalse(TEXT("No file written"), FPaths::FileExists(File));
			}
		});

		It(TEXT("round-trips through import with the same channels in the same order"), [this]()
		{
			if (USoundWave* Wave = Import(8, Mask7Point1))
			{
				ExpectRoundTrip(*Wave, Wave->GetName(), Wave->GetName(), false);
			}
		});

		It(TEXT("round-trips an AmbiX wave under its own name"), [this]()
		{
			if (USoundWave* Wave = Import(4, MaskQuad, TEXT("_ambix")))
			{
				ExpectRoundTrip(*Wave, Wave->GetName(), Wave->GetName(), true);
			}
		});

		It(TEXT("exports a FuMa wave as AmbiX, since import already reordered it"), [this]()
		{
			if (USoundWave* Wave = Import(4, MaskQuad, TEXT("_fuma")))
			{
				const FString AmbiXName = Wave->GetName().LeftChop(5) + TEXT("_ambix");
				ExpectRoundTrip(*Wave, Wave->GetName(), AmbiXName, true);
			}
		});
	});

	Describe(TEXT("LegacySurroundStems"), [this]()
	{
		It(TEXT("writes a mono file per filled slot with the frozen suffixes"), [this]()
		{
			SetCVar(TEXT("au.Export.LegacySurroundStems"), true);
			if (USoundWave* Wave = Import(8, Mask7Point1))
			{
				const FString File = Export(*Wave);
				TestFalse(TEXT("No interleaved file written"), FPaths::FileExists(File));
				ExpectLegacyStem(File, TEXT("_fl"), 0);
				ExpectLegacyStem(File, TEXT("_fr"), 1);
				ExpectLegacyStem(File, TEXT("_fc"), 2);
				ExpectLegacyStem(File, TEXT("_lf"), 3);
				// The frozen names: a 7.1 file's back pair lands in _sl/_sr and its side pair in _bl/_br.
				ExpectLegacyStem(File, TEXT("_sl"), 4);
				ExpectLegacyStem(File, TEXT("_sr"), 5);
				ExpectLegacyStem(File, TEXT("_bl"), 6);
				ExpectLegacyStem(File, TEXT("_br"), 7);
			}
		});

		It(TEXT("skips empty slots"), [this]()
		{
			SetCVar(TEXT("au.Export.LegacySurroundStems"), true);
			if (USoundWave* Wave = Import(4, MaskQuad))
			{
				const FString File = Export(*Wave);
				ExpectLegacyStem(File, TEXT("_fl"), 0);
				ExpectLegacyStem(File, TEXT("_sl"), 2);
				TempFiles.Add(LegacyStemPath(File, TEXT("_fc")));
				TestFalse(TEXT("No stem for an empty slot"), FPaths::FileExists(LegacyStemPath(File, TEXT("_fc"))));
			}
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
