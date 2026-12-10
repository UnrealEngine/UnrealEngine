// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Transform.h"
#include "AssetCompilingManager.h"
#include "AssetToolsModule.h"
#include "AsyncFunctionResult/AsyncFunctionResultContext.h"
#include "AudioAnalysisSubsystem.h"
#include "AudioAnalysisSubsystemTestNonFiniteWave.h"
#include "AudioDeviceManager.h"
#include "AudioEditorScriptingUtils.h"
#include "AudioSoundRenderer.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "IAssetTools.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/NamePermissionList.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopedCVar.h"
#include "ObjectTools.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundNodeModulator.h"
#include "Sound/SoundNodeWavePlayer.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(
	FAudioAnalyzeRenderedSoundsSpec,
	TEXT("Audio.Editor.AudioAnalysisSubsystem.AnalyzeRenderedSounds"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	static constexpr int32 WaveSampleRate = 48000;
	static constexpr float ToneAmplitude = 0.25f;

	static inline const FString TestFolder = TEXT("/Game/AudioAnalyzeRenderedSoundsSpec");

	UAudioAnalysisSubsystem* Subsystem = nullptr;
	TArray<TWeakObjectPtr<UObject>> Created;
	bool bPlatformHeadroomOverridden = false;
	TOptional<FString> SavedPlatformHeadroom;
	// Counts finished tests, so a continuation still ticking after its test timed out can tell and do nothing.
	int32 NumFinishedTests = 0;

	static float Tone(int32 Frame, float Amplitude = ToneAmplitude)
	{
		return Amplitude * static_cast<float>(FMath::Sin(UE_DOUBLE_TWO_PI * 1000.0 * Frame / WaveSampleRate));
	}

	// A wave made the way RenderSounds makes its own, in the transient package or, with a folder, as an asset. Every
	// channel holds the same samples.
	USoundWave* MakeWave(float Seconds, TFunctionRef<float(int32)> Sample, const FString& Folder = FString(), int32 NumChannels = 1)
	{
		const int32 NumFrames = FMath::RoundToInt32(Seconds * WaveSampleRate);
		TArray<float> Samples;
		Samples.SetNumUninitialized(NumFrames * NumChannels);
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			const float Value = Sample(Frame);
			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				Samples[Frame * NumChannels + Channel] = Value;
			}
		}

		UObject* Outer = GetTransientPackage();
		FName Name = MakeUniqueObjectName(Outer, USoundWave::StaticClass(), TEXT("SW_AnalyzeRenderedSoundsSpec"));
		EObjectFlags Flags = RF_Transient;
		if (!Folder.IsEmpty())
		{
			const FString PackageName = Folder / FString::Printf(TEXT("SW_AnalyzeRenderedSoundsSpec_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
			Outer = CreatePackage(*PackageName);
			Name = FName(*FPackageName::GetLongPackageAssetName(PackageName));
			Flags = RF_Public | RF_Standalone;
		}

		FString Problem;
		USoundWave* Wave = Audio::AnalysisSubsystem::CreateSoundWave(*Outer, Name, Flags, Samples, NumChannels, WaveSampleRate, Problem);
		TestEqual(TEXT("Wave creation problem"), Problem, FString());
		if (Wave)
		{
			Created.Add(Wave);
		}
		return Wave;
	}

	USoundWave* MakeToneWave(float Seconds, const FString& Folder = FString())
	{
		return MakeWave(Seconds, [](int32 Frame) { return Tone(Frame); }, Folder);
	}

	// A tone for level checks: stereo, which plays through its channel map unscaled (mono's upmix gain is a project
	// setting), and uncompressed, since a lossy codec moves a tone's sample peak.
	USoundWave* MakeLevelWave(float Amplitude)
	{
		USoundWave* Wave = MakeWave(0.5f, [Amplitude](int32 Frame) { return Tone(Frame, Amplitude); }, FString(), 2);
		if (Wave)
		{
			Wave->SetSoundAssetCompressionType(ESoundAssetCompressionType::PCM);
		}
		return Wave;
	}

	// A device reads the platform's headroom when it's created, so renders started after this use HeadroomDb.
	// AfterEach puts the setting back.
	void OverridePlatformHeadroomDb(float HeadroomDb)
	{
		if (!bPlatformHeadroomOverridden)
		{
			FString Saved;
			if (GConfig->GetString(TEXT("Audio"), TEXT("PlatformHeadroomDB"), Saved, GEngineIni))
			{
				SavedPlatformHeadroom = MoveTemp(Saved);
			}
			bPlatformHeadroomOverridden = true;
		}
		GConfig->SetFloat(TEXT("Audio"), TEXT("PlatformHeadroomDB"), HeadroomDb, GEngineIni);
	}

	void RestorePlatformHeadroom()
	{
		if (!bPlatformHeadroomOverridden)
		{
			return;
		}
		if (SavedPlatformHeadroom.IsSet())
		{
			GConfig->SetString(TEXT("Audio"), TEXT("PlatformHeadroomDB"), *SavedPlatformHeadroom.GetValue(), GEngineIni);
		}
		else
		{
			GConfig->RemoveKey(TEXT("Audio"), TEXT("PlatformHeadroomDB"), GEngineIni);
		}
		SavedPlatformHeadroom.Reset();
		bPlatformHeadroomOverridden = false;
	}

	USoundWave* MakeSilentLoop()
	{
		USoundWave* Wave = MakeWave(0.25f, [](int32) { return 0.f; });
		if (Wave)
		{
			Wave->bLooping = true;
		}
		return Wave;
	}

	template<typename T>
	T* NewTransient()
	{
		T* Object = NewObject<T>(GetTransientPackage());
		Created.Add(Object);
		return Object;
	}

	// Built without the cue editor's graph, which playback doesn't need.
	USoundCue* MakeCue(USoundWave& Wave, float Volume)
	{
		USoundCue* Cue = NewTransient<USoundCue>();
		Cue->VolumeMultiplier = 1.f;
		USoundNodeWavePlayer* WavePlayer = NewObject<USoundNodeWavePlayer>(Cue);
		WavePlayer->SetSoundWave(&Wave);
		Cue->AllNodes.Add(WavePlayer);
		USoundNodeModulator* Modulator = NewObject<USoundNodeModulator>(Cue);
		Modulator->VolumeMin = Volume;
		Modulator->VolumeMax = Volume;
		Modulator->PitchMin = 1.f;
		Modulator->PitchMax = 1.f;
		Modulator->ChildNodes.Add(WavePlayer);
		Cue->FirstNode = Modulator;
		Cue->AllNodes.Add(Modulator);
		Cue->CacheAggregateValues();
		return Cue;
	}

	// The project's main submix effects could change levels (a limiter would), so the level checks bypass them.
	static FAudioRenderSettings MakeDryRenderSettings()
	{
		FAudioRenderSettings Settings;
		Settings.bBypassMainSubmixEffects = true;
		return Settings;
	}

	// RaiseScriptError only reports from inside a script frame, which a direct C++ call doesn't have.
	static FString CaptureErrors(TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	UAudioAnalysisReportsResult* Start(const TArray<USoundBase*>& Sounds, const FAudioRenderSettings& RenderSettings, const FAudioAnalysisSettings& Settings = FAudioAnalysisSettings())
	{
		UAudioAnalysisReportsResult* Result = nullptr;
		const FString Raised = CaptureErrors([this, &Result, &Sounds, &RenderSettings, &Settings]()
		{
			Result = Subsystem->AnalyzeRenderedSounds(Sounds, RenderSettings, Settings);
		});
		TestEqual(TEXT("Raised error"), Raised, FString());
		TestNotNull(TEXT("Result"), Result);
		return Result;
	}

	// Calls Then once every one of Results is complete. Then ends the test itself.
	static void AfterAll(TArray<UAsyncFunctionResult*> Results, TFunction<void()>&& Then)
	{
		TArray<TStrongObjectPtr<UAsyncFunctionResult>> StrongResults;
		Algo::Transform(Results, StrongResults, [](UAsyncFunctionResult* Result) { return TStrongObjectPtr<UAsyncFunctionResult>(Result); });
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[StrongResults = MoveTemp(StrongResults), Then = MoveTemp(Then)](float)
			{
				for (const TStrongObjectPtr<UAsyncFunctionResult>& Result : StrongResults)
				{
					if (Result.IsValid() && !Result->bIsComplete)
					{
						return true;
					}
				}
				Then();
				return false;
			}));
	}

	// Measures Sounds and calls Check with the reports, failing if the call raised or the result has an error.
	void Measure(const TArray<USoundBase*>& Sounds, const FAudioRenderSettings& RenderSettings, const FAudioAnalysisSettings& Settings, const FDoneDelegate& Done, TFunction<void(const TArray<FAudioAnalysisReport>&)>&& Check)
	{
		UAudioAnalysisReportsResult* Result = Sounds.Contains(nullptr) ? nullptr : Start(Sounds, RenderSettings, Settings);
		if (!Result)
		{
			Done.Execute();
			return;
		}
		AfterAll({ Result }, [this, Done, Result = TStrongObjectPtr<UAudioAnalysisReportsResult>(Result), Expected = Sounds.Num(), Check = MoveTemp(Check)]()
		{
			TestEqual(TEXT("Result error"), Result->Error, FString());
			if (TestEqual(TEXT("Number of reports"), Result->Value.Num(), Expected))
			{
				Check(Result->Value);
			}
			Done.Execute();
		});
	}

	// Expects the result to fail with an error that contains each of Expected.
	void ExpectFailure(const TArray<USoundBase*>& Sounds, const FAudioRenderSettings& RenderSettings, const FDoneDelegate& Done, TArray<FString> Expected)
	{
		UAudioAnalysisReportsResult* Result = Sounds.Contains(nullptr) ? nullptr : Start(Sounds, RenderSettings);
		if (!Result)
		{
			Done.Execute();
			return;
		}
		AfterAll({ Result }, [this, Done, Result = TStrongObjectPtr<UAudioAnalysisReportsResult>(Result), Expected = MoveTemp(Expected)]()
		{
			ExpectParts(Result->Error, Expected);
			TestTrue(TEXT("No reports"), Result->Value.IsEmpty());
			Done.Execute();
		});
	}

	// Kept free of the expected text, which AddExpectedMessagePlain would otherwise match against a failure message.
	void ExpectParts(const FString& Message, const TArray<FString>& Expected)
	{
		for (int32 Index = 0; Index < Expected.Num(); ++Index)
		{
			if (!Message.Contains(Expected[Index]))
			{
				AddError(FString::Printf(TEXT("The error lacks expected part %d. It was: %s"), Index, *Message.Replace(*Expected[0], TEXT("<expected part 0>"))));
			}
		}
	}

	void ExpectRaise(const TArray<USoundBase*>& Sounds, const FAudioRenderSettings& RenderSettings, const FAudioAnalysisSettings& Settings, const TArray<FString>& Expected)
	{
		AddExpectedMessagePlain(Expected[0], ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		UAudioAnalysisReportsResult* Result = nullptr;
		const FString Raised = CaptureErrors([this, &Result, &Sounds, &RenderSettings, &Settings]()
		{
			Result = Subsystem->AnalyzeRenderedSounds(Sounds, RenderSettings, Settings);
		});
		TestNull(TEXT("Result"), Result);
		ExpectParts(Raised, Expected);
	}

	static FString DisplayPath(const UObject* Object)
	{
		return UE::Audio::EditorScripting::ToDisplayPath(Object);
	}

END_DEFINE_SPEC(FAudioAnalyzeRenderedSoundsSpec)

void FAudioAnalyzeRenderedSoundsSpec::Define()
{
	BeforeEach([this]()
	{
		Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAudioAnalysisSubsystem>() : nullptr;
		TestNotNull(TEXT("Subsystem"), Subsystem);
	});

	AfterEach([this]()
	{
		++NumFinishedTests;
		RestorePlatformHeadroom();

		TArray<UObject*> ToDelete;
		for (const TWeakObjectPtr<UObject>& Object : Created)
		{
			if (UObject* Live = Object.Get())
			{
				if (Live->IsAsset() && Live->GetOutermost() != GetTransientPackage())
				{
					ToDelete.Add(Live);
				}
				else
				{
					Live->MarkAsGarbage();
				}
			}
		}
		// Deleting also clears the editor's preview components, even for an empty list.
		if (!ToDelete.IsEmpty())
		{
			FAssetCompilingManager::Get().FinishCompilationForObjects(ToDelete);
			ObjectTools::ForceDeleteObjects(ToDelete, false /* bShowConfirmation */);
		}
		Created.Reset();
	});

	LatentIt(TEXT("measures a render as AnalyzeSoundWaves measures RenderSounds' wave of it"), [this](const FDoneDelegate& Done)
	{
		USoundWave* Wave = MakeToneWave(1.f);
		if (!Wave)
		{
			Done.Execute();
			return;
		}
		const FAudioRenderSettings RenderSettings = MakeDryRenderSettings();
		UAudioAnalysisReportsResult* Measured = Start({ Wave }, RenderSettings);
		UAudioRenderResult* Rendered = nullptr;
		const FString RenderRaised = CaptureErrors([this, &Rendered, Wave, &RenderSettings]()
		{
			Rendered = Subsystem->RenderSounds({ Wave }, RenderSettings, FString());
		});
		TestEqual(TEXT("RenderSounds raised"), RenderRaised, FString());
		if (!Measured || !Rendered)
		{
			Done.Execute();
			return;
		}

		AfterAll({ Measured, Rendered }, [this, Done, Wave, Measured = TStrongObjectPtr<UAudioAnalysisReportsResult>(Measured), Rendered = TStrongObjectPtr<UAudioRenderResult>(Rendered)]()
		{
			for (USoundWave* RenderedWave : Rendered->Value)
			{
				Created.Add(RenderedWave);
			}
			if (!TestEqual(TEXT("Result error"), Measured->Error, FString())
				|| !TestEqual(TEXT("RenderSounds error"), Rendered->Error, FString())
				|| !TestEqual(TEXT("Reports"), Measured->Value.Num(), 1)
				|| !TestEqual(TEXT("Rendered waves"), Rendered->Value.Num(), 1))
			{
				Done.Execute();
				return;
			}

			USoundWave* RenderedWave = Rendered->Value[0];
			UAudioAnalysisReportsResult* OfWave = nullptr;
			const FString Raised = CaptureErrors([this, &OfWave, RenderedWave]()
			{
				OfWave = Subsystem->AnalyzeSoundWaves({ RenderedWave }, FAudioAnalysisSettings());
			});
			TestEqual(TEXT("AnalyzeSoundWaves raised"), Raised, FString());
			if (!OfWave)
			{
				Done.Execute();
				return;
			}

			AfterAll({ OfWave }, [this, Done, Wave, Measured, OfWave = TStrongObjectPtr<UAudioAnalysisReportsResult>(OfWave)]()
			{
				if (TestEqual(TEXT("AnalyzeSoundWaves error"), OfWave->Error, FString()) && TestEqual(TEXT("AnalyzeSoundWaves reports"), OfWave->Value.Num(), 1))
				{
					const FAudioAnalysisReport& Report = Measured->Value[0];
					const FAudioAnalysisReport& Expected = OfWave->Value[0];
					TestEqual(TEXT("Sound"), Report.Sound.Get(), static_cast<USoundBase*>(Wave));
					TestTrue(TEXT("bRendered"), Report.bRendered);
					TestEqual(TEXT("Sample rate"), Report.SampleRate, Expected.SampleRate);
					TestEqual(TEXT("Channels"), Report.NumChannels, Expected.NumChannels);
					TestEqual(TEXT("Channel reports"), Report.Channels.Num(), Report.NumChannels);
					TestEqual(TEXT("Frames"), Report.NumFrames, Expected.NumFrames);
					TestTrue(TEXT("Audible"), Report.IntegratedLoudnessLufs > -40.f);
					// The wave holds the render rounded to 16 bits, about 98 dB down.
					TestEqual(TEXT("Integrated loudness"), Report.IntegratedLoudnessLufs, Expected.IntegratedLoudnessLufs, 0.01f);
					TestEqual(TEXT("Sample peak"), Report.SamplePeakDb, Expected.SamplePeakDb, 0.01f);
					TestEqual(TEXT("True peak"), Report.TruePeakDb, Expected.TruePeakDb, 0.01f);
					TestTrue(TEXT("No onsets unless asked for"), Report.OnsetTimesSeconds.IsEmpty());
					TestTrue(TEXT("No loudness curve unless asked for"), Report.LoudnessCurve.IsEmpty());
				}
				Done.Execute();
			});
		});
	});

	LatentIt(TEXT("measures a Sound Cue through its nodes, reporting the cue"), [this](const FDoneDelegate& Done)
	{
		USoundWave* Wave = MakeToneWave(1.f);
		USoundCue* Cue = Wave ? MakeCue(*Wave, 0.5f) : nullptr;
		Measure({ Wave, Cue }, MakeDryRenderSettings(), FAudioAnalysisSettings(), Done, [this, Cue](const TArray<FAudioAnalysisReport>& Reports)
		{
			TestEqual(TEXT("The second report is the cue's"), Reports[1].Sound.Get(), static_cast<USoundBase*>(Cue));
			TestEqual(TEXT("The cue's modulator halves the level"), Reports[1].IntegratedLoudnessLufs - Reports[0].IntegratedLoudnessLufs, -6.02f, 0.05f);
		});
	});

	LatentIt(TEXT("measures a peak over full scale that a rendered wave would clip"), [this](const FDoneDelegate& Done)
	{
		USoundWave* Wave = MakeLevelWave(0.9f);
		USoundCue* Louder = Wave ? MakeCue(*Wave, 4.f) : nullptr;
		Measure({ Louder }, MakeDryRenderSettings(), FAudioAnalysisSettings(), Done, [this](const TArray<FAudioAnalysisReport>& Reports)
		{
			TestTrue(FString::Printf(TEXT("Sample peak over full scale (%g dBFS)"), Reports[0].SamplePeakDb), Reports[0].SamplePeakDb > 1.f);
			TestTrue(TEXT("True peak at least the sample peak"), Reports[0].TruePeakDb >= Reports[0].SamplePeakDb);
		});
	});

	// Compared with a render at 0 dB, so the project's fixed routing and class gains cancel out. Dynamics on a submix
	// other than the main one, whose effects the dry settings clear, would not.
	LatentIt(TEXT("measures a sound after the platform's headroom, as the game plays it"), [this](const FDoneDelegate& Done)
	{
		TStrongObjectPtr<USoundWave> Wave(MakeLevelWave(ToneAmplitude));
		if (!Wave.IsValid())
		{
			Done.Execute();
			return;
		}
		OverridePlatformHeadroomDb(0.f);
		UAudioAnalysisReportsResult* AtUnity = Start({ Wave.Get() }, MakeDryRenderSettings());
		if (!AtUnity)
		{
			Done.Execute();
			return;
		}
		const int32 Test = NumFinishedTests;
		AfterAll({ AtUnity }, [this, Done, Wave, Test, AtUnity = TStrongObjectPtr<UAudioAnalysisReportsResult>(AtUnity)]()
		{
			// After a timeout, AfterEach has already put the setting back.
			if (NumFinishedTests != Test)
			{
				return;
			}
			OverridePlatformHeadroomDb(-6.f);
			UAudioAnalysisReportsResult* AtHeadroom = Start({ Wave.Get() }, MakeDryRenderSettings());
			if (!AtHeadroom)
			{
				Done.Execute();
				return;
			}
			AfterAll({ AtHeadroom }, [this, Done, AtUnity, AtHeadroom = TStrongObjectPtr<UAudioAnalysisReportsResult>(AtHeadroom)]()
			{
				const bool bBothMeasured = TestEqual(TEXT("Result error at 0 dB"), AtUnity->Error, FString())
					&& TestEqual(TEXT("Result error at -6 dB"), AtHeadroom->Error, FString())
					&& TestEqual(TEXT("Reports at 0 dB"), AtUnity->Value.Num(), 1)
					&& TestEqual(TEXT("Reports at -6 dB"), AtHeadroom->Value.Num(), 1);
				if (bBothMeasured)
				{
					TestEqual(TEXT("Sample peak change"), AtHeadroom->Value[0].SamplePeakDb - AtUnity->Value[0].SamplePeakDb, -6.f, 0.05f);
				}
				Done.Execute();
			});
		});
	});

	LatentIt(TEXT("measures DurationSeconds plus TailSeconds of the render"), [this](const FDoneDelegate& Done)
	{
		FAudioRenderSettings RenderSettings = MakeDryRenderSettings();
		RenderSettings.DurationSeconds = 0.75f;
		RenderSettings.TailSeconds = 0.25f;
		Measure({ MakeToneWave(0.25f) }, RenderSettings, FAudioAnalysisSettings(), Done, [this](const TArray<FAudioAnalysisReport>& Reports)
		{
			TestEqual(TEXT("Frames"), Reports[0].NumFrames, FMath::RoundToInt32(1.f * Reports[0].SampleRate));
			TestTrue(FString::Printf(TEXT("Trailing silence after the 0.25 s tone (%g s)"), Reports[0].TrailingSilenceSeconds), Reports[0].TrailingSilenceSeconds > 0.7f);
		});
	});

	LatentIt(TEXT("returns reports in input order"), [this](const FDoneDelegate& Done)
	{
		USoundWave* Long = MakeToneWave(0.5f);
		USoundWave* Short = MakeToneWave(0.1f);
		Measure({ Long, Short, Long }, MakeDryRenderSettings(), FAudioAnalysisSettings(), Done, [this, Long, Short](const TArray<FAudioAnalysisReport>& Reports)
		{
			TestEqual(TEXT("First sound"), Reports[0].Sound.Get(), static_cast<USoundBase*>(Long));
			TestEqual(TEXT("Second sound"), Reports[1].Sound.Get(), static_cast<USoundBase*>(Short));
			TestTrue(TEXT("The short sound's render is the shorter"), Reports[1].NumFrames < Reports[0].NumFrames);
			TestEqual(TEXT("Both measurements of the same sound match"), Reports[2].IntegratedLoudnessLufs, Reports[0].IntegratedLoudnessLufs, 0.f);
		});
	});

	LatentIt(TEXT("fills the optional measurements it's asked for"), [this](const FDoneDelegate& Done)
	{
		// Silent for 0.5 s, then a tone, for one clear onset.
		const int32 SilentFrames = WaveSampleRate / 2;
		USoundWave* Wave = MakeWave(1.5f, [SilentFrames](int32 Frame) { return Frame < SilentFrames ? 0.f : Tone(Frame); });
		FAudioAnalysisSettings Settings;
		Settings.bAnalyzeOnsets = true;
		Settings.bAnalyzeLoudnessCurve = true;
		Measure({ Wave }, MakeDryRenderSettings(), Settings, Done, [this](const TArray<FAudioAnalysisReport>& Reports)
		{
			TestTrue(TEXT("Loudness curve"), !Reports[0].LoudnessCurve.IsEmpty());
			const bool bFoundOnset = Reports[0].OnsetTimesSeconds.ContainsByPredicate([](float Time) { return Time > 0.4f && Time < 0.65f; });
			TestTrue(FString::Printf(TEXT("An onset where the tone starts (onsets at %s)"), *FString::JoinBy(Reports[0].OnsetTimesSeconds, TEXT(", "), [](float Time) { return FString::SanitizeFloat(Time); })), bFoundOnset);
		});
	});

	LatentIt(TEXT("measures a read-only sound, since nothing is created"), [this](const FDoneDelegate& Done)
	{
		const FString ReadOnlyFolder = TestFolder / TEXT("ReadOnly");
		USoundWave* ReadOnly = MakeToneWave(0.1f, ReadOnlyFolder);
		if (!ReadOnly)
		{
			Done.Execute();
			return;
		}
		const FName Owner(TEXT("AudioAnalyzeRenderedSoundsSpec"));
		const TSharedRef<FPathPermissionList>& Writable = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get().GetWritableFolderPermissionList();
		Writable->AddDenyListItem(Owner, ReadOnlyFolder);
		ON_SCOPE_EXIT
		{
			Writable->UnregisterOwner(Owner);
		};
		if (!TestTrue(TEXT("The sound is read-only"), FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get().IsAssetReadOnly(FAssetData(ReadOnly))))
		{
			Done.Execute();
			return;
		}
		Measure({ ReadOnly }, MakeDryRenderSettings(), FAudioAnalysisSettings(), Done, [this, ReadOnly](const TArray<FAudioAnalysisReport>& Reports)
		{
			TestEqual(TEXT("Sound"), Reports[0].Sound.Get(), static_cast<USoundBase*>(ReadOnly));
		});
	});

	LatentIt(TEXT("completes an empty batch with no reports"), [this](const FDoneDelegate& Done)
	{
		Measure({}, FAudioRenderSettings(), FAudioAnalysisSettings(), Done, [](const TArray<FAudioAnalysisReport>&) {});
	});

	LatentIt(TEXT("fails the result naming a sound that doesn't play"), [this](const FDoneDelegate& Done)
	{
		USoundWave* Wave = MakeToneWave(0.1f);
		USoundCue* Empty = NewTransient<USoundCue>();
		ExpectFailure({ Wave, Empty }, FAudioRenderSettings(), Done, { FString::Printf(TEXT("AnalyzeRenderedSounds: '%s' didn't play"), *DisplayPath(Empty)) });
	});

	LatentIt(TEXT("fails the result naming a sound whose render holds samples that aren't finite numbers"), [this](const FDoneDelegate& Done)
	{
		USoundWave* Wave = MakeToneWave(0.1f);
		UAudioAnalysisSubsystemTestNonFiniteWave* NonFinite = NewTransient<UAudioAnalysisSubsystemTestNonFiniteWave>();
		FAudioRenderSettings RenderSettings = MakeDryRenderSettings();
		RenderSettings.DurationSeconds = 0.1f;
		ExpectFailure({ Wave, NonFinite }, RenderSettings, Done, {
			FString::Printf(TEXT("AnalyzeRenderedSounds: '%s' rendered "), *DisplayPath(NonFinite)),
			TEXT(" samples that aren't finite numbers (NaN or infinity), so it couldn't be measured") });
	});

	LatentIt(TEXT("fails the result when a killswitch it needs is set to 0 during the render"), FTimespan::FromSeconds(60.0), [this](const FDoneDelegate& Done)
	{
		FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
		USoundWave* Wave = MakeToneWave(0.25f);
		if (!DeviceManager || !Wave)
		{
			TestNotNull(TEXT("Audio device manager"), DeviceManager);
			Done.Execute();
			return;
		}
		Wave->bLooping = true;
		FAudioRenderSettings RenderSettings;
		RenderSettings.DurationSeconds = 2.f;
		const int32 NumDevicesBefore = DeviceManager->GetNumActiveAudioDevices();
		// One block per editor tick, so the render is still running when the killswitch changes.
		TSharedRef<FScopedCVar<float>> NoBudget = MakeShared<FScopedCVar<float>>(TEXT("au.AudioAnalysis.RenderBudgetMs"), 0.f);
		UAudioAnalysisReportsResult* Result = Start({ Wave }, RenderSettings);
		if (!Result)
		{
			Done.Execute();
			return;
		}

		// Switched off once the render is under way, as a hotfix would arrive, and restored when the test ends.
		TSharedRef<TOptional<FScopedCVar<bool>>> SwitchedOff = MakeShared<TOptional<FScopedCVar<bool>>>();
		TSharedRef<int32> NumTicks = MakeShared<int32>(0);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[this, Done, DeviceManager, NumDevicesBefore, NoBudget, SwitchedOff, NumTicks, StrongResult = TStrongObjectPtr<UAudioAnalysisReportsResult>(Result)](float)
			{
				++(*NumTicks);
				if (*NumTicks == 3)
				{
					TestFalse(TEXT("Still rendering when the killswitch changes"), StrongResult->bIsComplete);
					TestEqual(TEXT("The render has its own device"), static_cast<int32>(DeviceManager->GetNumActiveAudioDevices()), NumDevicesBefore + 1);
					SwitchedOff->Emplace(TEXT("au.AllowDevicesNotUpdatedByManager"), false);
					return true;
				}
				if (!StrongResult->bIsComplete)
				{
					return true;
				}
				ExpectParts(StrongResult->Error, { TEXT("AnalyzeRenderedSounds: au.AllowDevicesNotUpdatedByManager was set to 0 during the render") });
				TestTrue(TEXT("No reports"), StrongResult->Value.IsEmpty());
				TestEqual(TEXT("The render's device is released"), static_cast<int32>(DeviceManager->GetNumActiveAudioDevices()), NumDevicesBefore);
				SwitchedOff->Reset();
				Done.Execute();
				return false;
			}));
	});

	LatentIt(TEXT("completes a canceled call with an error and releases its device"), [this](const FDoneDelegate& Done)
	{
		FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
		USoundWave* Wave = MakeToneWave(0.5f);
		if (!DeviceManager || !Wave)
		{
			TestNotNull(TEXT("Audio device manager"), DeviceManager);
			Done.Execute();
			return;
		}
		Wave->bLooping = true;

		FAudioRenderSettings RenderSettings;
		RenderSettings.DurationSeconds = 600.f;
		const int32 NumDevicesBefore = DeviceManager->GetNumActiveAudioDevices();
		UAudioAnalysisReportsResult* Result = Start({ Wave }, RenderSettings);
		if (!Result)
		{
			Done.Execute();
			return;
		}

		// Canceled once the render is under way, as the MCP dispatcher does.
		UE::AsyncFunctionResult::FCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
		TSharedRef<int32> NumTicks = MakeShared<int32>(0);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[this, Done, DeviceManager, NumDevicesBefore, StrongResult = TStrongObjectPtr<UAudioAnalysisReportsResult>(Result), NumTicks, Source](float)
			{
				++(*NumTicks);
				if (*NumTicks == 3)
				{
					TestEqual(TEXT("The render has its own device"), static_cast<int32>(DeviceManager->GetNumActiveAudioDevices()), NumDevicesBefore + 1);
					StrongResult->SetToolCallContext(UE::AsyncFunctionResult::FAsyncFunctionResultContext{ .CancellationToken = Source });
					Source->Cancel();
					return true;
				}
				if (!StrongResult->bIsComplete)
				{
					return true;
				}
				TestEqual(TEXT("Result error"), StrongResult->Error, FString(TEXT("AnalyzeRenderedSounds: canceled")));
				TestTrue(TEXT("No reports"), StrongResult->Value.IsEmpty());
				TestEqual(TEXT("The render's device is released"), static_cast<int32>(DeviceManager->GetNumActiveAudioDevices()), NumDevicesBefore);
				Done.Execute();
				return false;
			}));
	});

	// With a generous render budget the short sounds render in the first tick, so their measurements have started, and
	// may still be running, when the call is canceled during the long sound's render, which takes many ticks.
	LatentIt(TEXT("completes a call canceled after some of its sounds have rendered"), [this](const FDoneDelegate& Done)
	{
		FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
		USoundWave* Short = MakeToneWave(0.1f);
		USoundWave* Long = MakeToneWave(120.f);
		if (!DeviceManager || !Short || !Long)
		{
			TestNotNull(TEXT("Audio device manager"), DeviceManager);
			Done.Execute();
			return;
		}

		FAudioAnalysisSettings Settings;
		Settings.bAnalyzeOnsets = true;
		Settings.bAnalyzeLoudnessCurve = true;
		Settings.bAnalyzeLoudnessRange = true;
		const int32 NumDevicesBefore = DeviceManager->GetNumActiveAudioDevices();
		TSharedRef<FScopedCVar<float>> Budget = MakeShared<FScopedCVar<float>>(TEXT("au.AudioAnalysis.RenderBudgetMs"), 50.f);
		UAudioAnalysisReportsResult* Result = Start({ Short, Short, Short, Long }, FAudioRenderSettings(), Settings);
		if (!Result)
		{
			Done.Execute();
			return;
		}

		UE::AsyncFunctionResult::FCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
		TSharedRef<int32> NumTicks = MakeShared<int32>(0);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[this, Done, DeviceManager, NumDevicesBefore, Budget, StrongResult = TStrongObjectPtr<UAudioAnalysisReportsResult>(Result), NumTicks, Source](float)
			{
				++(*NumTicks);
				if (*NumTicks == 5)
				{
					TestFalse(TEXT("Still rendering the long sound when canceled"), StrongResult->bIsComplete);
					StrongResult->SetToolCallContext(UE::AsyncFunctionResult::FAsyncFunctionResultContext{ .CancellationToken = Source });
					Source->Cancel();
					return true;
				}
				if (!StrongResult->bIsComplete)
				{
					return true;
				}
				TestEqual(TEXT("Result error"), StrongResult->Error, FString(TEXT("AnalyzeRenderedSounds: canceled")));
				TestTrue(TEXT("No reports"), StrongResult->Value.IsEmpty());
				TestEqual(TEXT("Every render's device is released"), static_cast<int32>(DeviceManager->GetNumActiveAudioDevices()), NumDevicesBefore);
				Done.Execute();
				return false;
			}));
	});

	Describe(TEXT("raises"), [this]()
	{
		It(TEXT("for None, naming its index"), [this]()
		{
			ExpectRaise({ MakeToneWave(0.1f), nullptr }, FAudioRenderSettings(), FAudioAnalysisSettings(), { TEXT("AnalyzeRenderedSounds: Sounds[1] must not be None") });
		});

		It(TEXT("for a sound in a folder the user cannot see"), [this]()
		{
			const FString HiddenFolder = TestFolder / TEXT("Hidden");
			USoundWave* Hidden = MakeToneWave(0.1f, HiddenFolder);
			if (!Hidden)
			{
				return;
			}
			const FName Owner(TEXT("AudioAnalyzeRenderedSoundsSpec"));
			const TSharedRef<FPathPermissionList>& Folders = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get().GetFolderPermissionList();
			Folders->AddDenyListItem(Owner, HiddenFolder);
			ON_SCOPE_EXIT
			{
				Folders->UnregisterOwner(Owner);
			};
			ExpectRaise({ Hidden }, FAudioRenderSettings(), FAudioAnalysisSettings(), { FString::Printf(TEXT("AnalyzeRenderedSounds: '%s' is not accessible"), *DisplayPath(Hidden)) });
		});

		It(TEXT("for a looping sound with no DurationSeconds"), [this]()
		{
			USoundWave* Loop = MakeSilentLoop();
			ExpectRaise({ Loop }, FAudioRenderSettings(), FAudioAnalysisSettings(), { FString::Printf(TEXT("AnalyzeRenderedSounds: '%s' loops, so DurationSeconds must be more than 0"), *DisplayPath(Loop)) });
		});

		It(TEXT("for a negative TailSeconds"), [this]()
		{
			FAudioRenderSettings RenderSettings;
			RenderSettings.TailSeconds = -0.5f;
			ExpectRaise({ MakeToneWave(0.1f) }, RenderSettings, FAudioAnalysisSettings(), { TEXT("AnalyzeRenderedSounds: TailSeconds must be finite, at least 0 and at most 600, not -0.5") });
		});

		It(TEXT("for a parameter the sound doesn't take"), [this]()
		{
			USoundWave* Wave = MakeToneWave(0.1f);
			FAudioRenderSettings RenderSettings;
			FAudioParameter Untyped;
			Untyped.ParamName = TEXT("Untyped");
			RenderSettings.Parameters.Add(Untyped);
			ExpectRaise({ Wave }, RenderSettings, FAudioAnalysisSettings(), { FString::Printf(TEXT("AnalyzeRenderedSounds: Parameters[0] ('Untyped') isn't a valid parameter for '%s'"), *DisplayPath(Wave)) });
		});

		It(TEXT("for a SilenceThresholdDb over 0"), [this]()
		{
			FAudioAnalysisSettings Settings;
			Settings.SilenceThresholdDb = 1.f;
			ExpectRaise({ MakeToneWave(0.1f) }, FAudioRenderSettings(), Settings, { TEXT("AnalyzeRenderedSounds: SilenceThresholdDb must be a finite dBFS level of at most 0, not 1") });
		});

		It(TEXT("for a LoudnessCurveIntervalSeconds under one block step"), [this]()
		{
			FAudioAnalysisSettings Settings;
			Settings.bAnalyzeLoudnessCurve = true;
			Settings.LoudnessCurveIntervalSeconds = 0.05f;
			ExpectRaise({ MakeToneWave(0.1f) }, FAudioRenderSettings(), Settings, { TEXT("AnalyzeRenderedSounds: LoudnessCurveIntervalSeconds must be finite and at least 0.1, not 0.05") });
		});

		It(TEXT("while a device behaviour the render needs is switched off"), [this]()
		{
			const FScopedCVar<bool> AllowRenderOnRequestOnly(TEXT("au.nrt.AllowRenderOnRequestOnly"), false);
			ExpectRaise({ MakeToneWave(0.1f) }, FAudioRenderSettings(), FAudioAnalysisSettings(), { TEXT("AnalyzeRenderedSounds: offline renders need au.nrt.AllowRenderOnRequestOnly=1") });
		});

		It(TEXT("once, naming every problem, before doing any work"), [this]()
		{
			USoundWave* Loop = MakeSilentLoop();
			FAudioRenderSettings RenderSettings;
			RenderSettings.TailSeconds = -1.f;
			FAudioAnalysisSettings Settings;
			Settings.SilenceThresholdDb = 1.f;
			ExpectRaise({ nullptr, Loop }, RenderSettings, Settings, {
				TEXT("AnalyzeRenderedSounds: TailSeconds must be finite, at least 0 and at most 600, not -1"),
				TEXT("; SilenceThresholdDb must be a finite dBFS level of at most 0, not 1"),
				TEXT("; Sounds[0] must not be None") });
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
