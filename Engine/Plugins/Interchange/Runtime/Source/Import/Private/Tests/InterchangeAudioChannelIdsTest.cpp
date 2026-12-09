// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "InterchangeManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "Sound/SoundWave.h"

namespace UE::Interchange::Private
{
	namespace
	{
		// FL FR FC LFE SL SR
		constexpr uint32 Mask5Point1Side = 0x60F;

		template<typename T>
		void Append(TArray<uint8>& Out, T Value)
		{
			Out.Append(reinterpret_cast<const uint8*>(&Value), sizeof(T));
		}

		// 24-bit, so the payload goes through the conversion that rewrites the header.
		TArray<uint8> MakeSixChannel24BitWave(uint32 ChannelMask)
		{
			constexpr int32 NumChannels = 6;
			constexpr int32 NumFrames = 480;
			constexpr int32 SampleRate = 48000;
			constexpr int32 BytesPerSample = 3;
			constexpr uint32 DataSize = NumFrames * NumChannels * BytesPerSample;
			constexpr uint16 BlockAlign = NumChannels * BytesPerSample;

			TArray<uint8> Wave;
			Wave.Append(reinterpret_cast<const uint8*>("RIFF"), 4);
			Append<uint32>(Wave, 4 + (8 + 40) + (8 + DataSize));
			Wave.Append(reinterpret_cast<const uint8*>("WAVEfmt "), 8);
			Append<uint32>(Wave, 40);
			Append<uint16>(Wave, 0xFFFE);
			Append<uint16>(Wave, NumChannels);
			Append<uint32>(Wave, SampleRate);
			Append<uint32>(Wave, SampleRate * BlockAlign);
			Append<uint16>(Wave, BlockAlign);
			Append<uint16>(Wave, 24);
			Append<uint16>(Wave, 22);
			Append<uint16>(Wave, 24);
			Append<uint32>(Wave, ChannelMask);
			// KSDATAFORMAT_SUBTYPE_PCM
			static constexpr uint8 PcmSubformat[16] = { 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 };
			Wave.Append(PcmSubformat, sizeof(PcmSubformat));
			Wave.Append(reinterpret_cast<const uint8*>("data"), 4);
			Append<uint32>(Wave, DataSize);
			Wave.AddZeroed(DataSize);
			return Wave;
		}

		// Returns the previous value, to put back when the test ends.
		FString SetConsoleVariable(const TCHAR* Name, const TCHAR* Value)
		{
			FString Previous;
			if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
			{
				Previous = CVar->GetString();
				CVar->Set(Value, ECVF_SetByCode);
			}
			return Previous;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FInterchangeAudioChannelIdsTest,
		"Interchange.Import.Audio.ChannelIds",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FInterchangeAudioChannelIdsTest::RunTest(const FString& Parameters)
	{
		const TCHAR* WavImportCVar = TEXT("Interchange.FeatureFlags.Import.Audio.WAV");
		const TCHAR* ChannelMaskCVar = TEXT("au.Import.UseChannelMask");
		if (!TestNotNull(TEXT("WAV import cvar exists"), IConsoleManager::Get().FindConsoleVariable(WavImportCVar))
			|| !TestNotNull(TEXT("Channel mask cvar exists"), IConsoleManager::Get().FindConsoleVariable(ChannelMaskCVar)))
		{
			return false;
		}
		const FString PreviousWavImport = SetConsoleVariable(WavImportCVar, TEXT("1"));
		const FString PreviousChannelMask = SetConsoleVariable(ChannelMaskCVar, TEXT("1"));

		const FString UniqueName = TEXT("SW_InterchangeChannelIds_") + FGuid::NewGuid().ToString(EGuidFormats::Short);
		const FString SourceFilename = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("InterchangeAudioTests"), UniqueName + TEXT(".wav"));
		TArray<UObject*> ImportedObjects;
		ON_SCOPE_EXIT
		{
			ObjectTools::ForceDeleteObjects(ImportedObjects, false /* bShowConfirmation */);
			IFileManager::Get().Delete(*SourceFilename, false, true);
			SetConsoleVariable(WavImportCVar, *PreviousWavImport);
			SetConsoleVariable(ChannelMaskCVar, *PreviousChannelMask);
		};

		if (!TestTrue(TEXT("Wrote test wave"), FFileHelper::SaveArrayToFile(MakeSixChannel24BitWave(Mask5Point1Side), *SourceFilename)))
		{
			return false;
		}

		FImportAssetParameters ImportParameters;
		ImportParameters.bIsAutomated = true;
		ImportParameters.DestinationName = UniqueName;
		{
			FScopedSourceData SourceData(SourceFilename);
			TestTrue(TEXT("Imports through Interchange"), UInterchangeManager::GetInterchangeManager().ImportAsset(TEXT("/Game/Automation/InterchangeAudioChannelIds"), SourceData.GetSourceData(), ImportParameters, ImportedObjects));
		}

		USoundWave* Wave = ImportedObjects.Num() == 1 ? Cast<USoundWave>(ImportedObjects[0]) : nullptr;
		if (Wave == nullptr)
		{
			AddError(TEXT("Imported a Sound Wave"));
			return false;
		}

		const TArray<FName> Expected = { TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("FrontCenter"), TEXT("LowFrequency"), TEXT("SideLeft"), TEXT("SideRight") };
		const FString Recorded = FString::JoinBy(Wave->ChannelIds, TEXT(" "), [](FName Id) { return Id.ToString(); });
		TestTrue(FString::Printf(TEXT("Recorded channel ids [%s] are the file's 5.1 side layout"), *Recorded), Wave->ChannelIds == Expected);
		return true;
	}
}

#endif
