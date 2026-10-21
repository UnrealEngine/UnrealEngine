// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Audio.h"
#include "AudioEditorModule.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "Sound/SoundWave.h"
#include "UObject/UnrealType.h"
#include "WaveformEditorSubsystem.h"
#include "WaveformTransformationTrimFade.h"

BEGIN_DEFINE_SPEC(
	FWaveformEditorSubsystemSpec,
	TEXT("Audio.WaveformEditor.Subsystem"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	static constexpr int32 SampleRate = 48000;
	static constexpr double TrimEndSeconds = 0.5;
	const FString PackagePath = TEXT("/Game/WaveformEditorSubsystemSpec");

	UWaveformEditorSubsystem* Subsystem = nullptr;
	USoundWave* Source = nullptr;
	TArray<TWeakObjectPtr<USoundWave>> Created;

	// One second of mono sine with a trim to the first half.
	void InitSource()
	{
		TArray<int16> Samples;
		Samples.SetNumUninitialized(SampleRate);
		for (int32 Index = 0; Index < SampleRate; ++Index)
		{
			Samples[Index] = static_cast<int16>(16384.f * FMath::Sin(UE_TWO_PI * 440.f * Index / SampleRate));
		}

		TArray<uint8> WaveFile;
		SerializeWaveFile(WaveFile, reinterpret_cast<const uint8*>(Samples.GetData()), Samples.Num() * sizeof(int16), 1, SampleRate);

		Source = NewObject<USoundWave>();
		Source->RawData.UpdatePayload(FSharedBuffer::Clone(WaveFile.GetData(), WaveFile.Num()));
		Source->SetImportedSampleRate(SampleRate);
		Source->SetSampleRate(SampleRate);
		Source->NumChannels = 1;
		Source->TotalSamples = Samples.Num();
		Source->Duration = 1.f;

		UWaveformTransformationTrimFade* Trim = NewObject<UWaveformTransformationTrimFade>(Source);
		Trim->EndTime = TrimEndSeconds;
		Source->Transformations = { Trim };
		FPropertyChangedEvent ChangedEvent(FindFProperty<FProperty>(USoundWave::StaticClass(), GET_MEMBER_NAME_CHECKED(USoundWave, Transformations)));
		Source->PostEditChangeProperty(ChangedEvent);
	}

	FString NewAssetName() const
	{
		return FString::Printf(TEXT("SW_Spec_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
	}

	// RaiseScriptError only reports from inside a script frame, which a direct C++ call doesn't have.
	USoundWave* Export(USoundWave* SoundWave, const FString& AssetName, EWaveformExportChannelFormat ChannelFormat, FString& OutRaised)
	{
		USoundWave* Result = nullptr;
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([this, SoundWave, &AssetName, ChannelFormat, &Result]()
		{
			Result = Subsystem->ExportTransformedSoundWave(SoundWave, PackagePath, AssetName, ChannelFormat);
		});
		OutRaised = Capture.GetCapturedMessage();
		Created.Add(Result);
		return Result;
	}

	USoundWave* ExportExpectingSuccess(EWaveformExportChannelFormat ChannelFormat = EWaveformExportChannelFormat::Default)
	{
		FString Raised;
		USoundWave* Result = Export(Source, NewAssetName(), ChannelFormat, Raised);
		TestEqual(TEXT("Raised error"), Raised, FString());
		TestNotNull(TEXT("Exported wave"), Result);
		return Result;
	}

	void ExpectRaises(USoundWave* SoundWave, const FString& AssetName, const FString& ExpectedSubstring)
	{
		FString Raised;
		TestNull(TEXT("Exported wave"), Export(SoundWave, AssetName, EWaveformExportChannelFormat::Default, Raised));
		TestTrue(FString::Printf(TEXT("'%s' contains '%s'"), *Raised, *ExpectedSubstring), Raised.Contains(ExpectedSubstring));
	}

END_DEFINE_SPEC(FWaveformEditorSubsystemSpec)

void FWaveformEditorSubsystemSpec::Define()
{
	BeforeEach([this]()
	{
		Subsystem = GEditor->GetEditorSubsystem<UWaveformEditorSubsystem>();
		InitSource();
	});

	AfterEach([this]()
	{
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
	});

	Describe(TEXT("ExportTransformedSoundWave"), [this]()
	{
		It(TEXT("writes the trimmed audio to a new wave with no transformations"), [this]()
		{
			USoundWave* Exported = ExportExpectingSuccess();
			if (!Exported)
			{
				return;
			}
			TestEqual(TEXT("Package"), Exported->GetPackage()->GetName(), PackagePath / Exported->GetName());
			TestEqual(TEXT("Channels"), static_cast<int32>(Exported->NumChannels), 1);
			TestTrue(FString::Printf(TEXT("Duration %f is the trimmed length"), Exported->Duration), FMath::IsNearlyEqual(Exported->Duration, static_cast<float>(TrimEndSeconds), 0.01f));
			TestEqual(TEXT("Exported transformations"), Exported->Transformations.Num(), 0);
			TestEqual(TEXT("Source transformations"), Source->Transformations.Num(), 1);
		});

		It(TEXT("copies the source's settings"), [this]()
		{
			Source->Volume = 0.5f;
			USoundWave* Exported = ExportExpectingSuccess();
			if (Exported)
			{
				TestEqual(TEXT("Volume"), Exported->Volume, 0.5f);
			}
		});

		It(TEXT("upmixes to stereo when asked"), [this]()
		{
			USoundWave* Exported = ExportExpectingSuccess(EWaveformExportChannelFormat::Stereo);
			if (Exported)
			{
				TestEqual(TEXT("Channels"), static_cast<int32>(Exported->NumChannels), 2);
			}
		});

		It(TEXT("raises for a missing sound wave"), [this]()
		{
			ExpectRaises(nullptr, NewAssetName(), TEXT("must not be None"));
		});

		It(TEXT("raises when the asset already exists"), [this]()
		{
			USoundWave* Exported = ExportExpectingSuccess();
			if (Exported)
			{
				ExpectRaises(Source, Exported->GetName(), TEXT("already exists"));
			}
		});

		It(TEXT("raises where the Waveform Editor is restricted"), [this]()
		{
			IAudioEditorModule& AudioEditorModule = FModuleManager::LoadModuleChecked<IAudioEditorModule>("AudioEditor");
			const bool bWasRestricted = AudioEditorModule.IsRestrictedMode();
			AudioEditorModule.SetRestrictedMode(true);
			ON_SCOPE_EXIT
			{
				AudioEditorModule.SetRestrictedMode(bWasRestricted);
			};
			ExpectRaises(Source, NewAssetName(), TEXT("isn't available"));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
