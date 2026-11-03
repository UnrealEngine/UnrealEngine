// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include <limits>

#include "AssetCompilingManager.h"
#include "AssetToolsModule.h"
#include "AsyncFunctionResult/AsyncFunctionResultContext.h"
#include "Audio/AudioSpeakers.h"
#include "AudioAnalysisSubsystem.h"
#include "AudioAnalysisSubsystemTestListener.h"
#include "AudioAnalysisSubsystemTestTransformations.h"
#include "AudioEditorModule.h"
#include "AudioEditorScriptingUtils.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "EditorSubsystem.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "IAssetTools.h"
#include "Math/RandomStream.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "Tasks/Task.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

BEGIN_DEFINE_SPEC(
	FAudioAnalysisSubsystemSpec,
	TEXT("Audio.Editor.AudioAnalysisSubsystem"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	static constexpr int32 SampleRate = 48000;
	static constexpr float FloorDb = FAudioAnalysisReport::FloorDb;

	// BS.1770: a 1 kHz sine at -20 dBFS peak reads -23.01 LUFS on one channel. The analyzer's FFT K-weighting is close
	// to the filter the standard specifies, not identical.
	static constexpr float SineAmplitude = 0.1f;
	static constexpr float SineLufs = -23.01f;
	static constexpr float LufsTolerance = 0.2f;

	// WAVEFORMATEXTENSIBLE dwChannelMask values.
	static constexpr uint32 MaskQuad = 0x33;			// FL FR BL BR
	static constexpr uint32 Mask5Point1 = 0x3F;		// FL FR FC LFE BL BR

	static inline const FString TestFolder = TEXT("/Game/AudioAnalysisSubsystemSpec");

	UAudioAnalysisSubsystem* Subsystem = nullptr;
	TArray<FString> TempFiles;
	TArray<TWeakObjectPtr<UObject>> Created;

	using FSampleFunction = TFunction<float(int32 Frame, int32 Channel)>;

	// In double: a float phase loses the exact sample values of a long sine.
	static float Sine(int32 Frame, double Frequency, float Amplitude, double PhaseRadians = 0.0)
	{
		return Amplitude * static_cast<float>(FMath::Sin(UE_DOUBLE_TWO_PI * Frequency * Frame / SampleRate + PhaseRadians));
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

	// A 16-bit PCM WAV file. More than two channels use WAVE_FORMAT_EXTENSIBLE with ChannelMask.
	static TArray<uint8> MakeWaveFile(int32 NumChannels, int32 NumFrames, const FSampleFunction& Sample, uint32 ChannelMask)
	{
		const bool bIsExtensible = NumChannels > 2;
		const uint32 FormatSize = bIsExtensible ? 40 : 16;
		const uint32 DataSize = NumFrames * NumChannels * sizeof(int16);
		const uint16 BlockAlign = static_cast<uint16>(NumChannels * sizeof(int16));

		TArray<uint8> Wave;
		AppendBytes(Wave, "RIFF", 4);
		Append<uint32>(Wave, 4 + (8 + FormatSize) + (8 + DataSize));
		AppendBytes(Wave, "WAVE", 4);

		AppendBytes(Wave, "fmt ", 4);
		Append<uint32>(Wave, FormatSize);
		Append<uint16>(Wave, bIsExtensible ? 0xFFFE : 1);
		Append<uint16>(Wave, static_cast<uint16>(NumChannels));
		Append<uint32>(Wave, SampleRate);
		Append<uint32>(Wave, SampleRate * BlockAlign);
		Append<uint16>(Wave, BlockAlign);
		Append<uint16>(Wave, 16);
		if (bIsExtensible)
		{
			Append<uint16>(Wave, 22);
			Append<uint16>(Wave, 16);
			Append<uint32>(Wave, ChannelMask);
			// KSDATAFORMAT_SUBTYPE_PCM
			static constexpr uint8 PcmSubformat[16] = { 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 };
			AppendBytes(Wave, PcmSubformat, sizeof(PcmSubformat));
		}

		AppendBytes(Wave, "data", 4);
		Append<uint32>(Wave, DataSize);
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				Append<int16>(Wave, static_cast<int16>(FMath::Clamp(FMath::RoundToInt32(Sample(Frame, Channel) * 32768.f), -32768, 32767)));
			}
		}
		return Wave;
	}

	// Imports generated audio the way a user would, so the wave also gets the stored LUFS and peak.
	USoundWave* ImportWave(int32 NumChannels, float Seconds, const FSampleFunction& Sample, uint32 ChannelMask = 0, const FString& Folder = TestFolder)
	{
		const FString Name = FString::Printf(TEXT("SW_AudioAnalysisSpec_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / Name + TEXT(".wav"));
		const int32 NumFrames = FMath::RoundToInt32(Seconds * SampleRate);
		if (!TestTrue(TEXT("Wrote test wave"), FFileHelper::SaveArrayToFile(MakeWaveFile(NumChannels, NumFrames, Sample, ChannelMask), *File)))
		{
			return nullptr;
		}
		TempFiles.Add(File);

		UPackage* Package = CreatePackage(*(Folder / Name));
		USoundWave* Wave = FModuleManager::LoadModuleChecked<IAudioEditorModule>("AudioEditor").ImportSoundWave(Package, Name, File);
		Created.Add(Wave);
		TestNotNull(TEXT("Imported wave"), Wave);
		return Wave;
	}

	USoundWave* ImportMonoSine(float Seconds, float Amplitude = SineAmplitude)
	{
		return ImportWave(1, Seconds, [Amplitude](int32 Frame, int32 Channel)
		{
			return Sine(Frame, 1000.f, Amplitude);
		});
	}

	template<typename T>
	T* NewTransient()
	{
		T* Object = NewObject<T>(GetTransientPackage());
		Created.Add(Object);
		return Object;
	}

	// RaiseScriptError only reports from inside a script frame, which a direct C++ call doesn't have.
	FString CaptureErrors(TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	UAudioAnalysisReportsResult* Start(const TArray<USoundWave*>& Waves, const FAudioAnalysisSettings& Settings)
	{
		UAudioAnalysisReportsResult* Result = nullptr;
		const FString Raised = CaptureErrors([this, &Result, &Waves, &Settings]()
		{
			Result = Subsystem->AnalyzeSoundWaves(Waves, Settings);
		});
		TestEqual(TEXT("Raised error"), Raised, FString());
		TestNotNull(TEXT("Result"), Result);
		return Result;
	}

	// Calls OnComplete once Result completes, then Done.
	void WhenComplete(UAudioAnalysisReportsResult* Result, const FDoneDelegate& Done, TFunction<void(UAudioAnalysisReportsResult&)>&& OnComplete)
	{
		if (!Result)
		{
			Done.Execute();
			return;
		}

		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[StrongResult = TStrongObjectPtr<UAudioAnalysisReportsResult>(Result), Done, OnComplete = MoveTemp(OnComplete)](float)
			{
				if (!StrongResult->bIsComplete)
				{
					return true;
				}
				OnComplete(*StrongResult);
				Done.Execute();
				return false;
			}));
	}

	// Analyzes Waves and calls Check with the reports, failing if the call raised or the result has an error.
	void Analyze(const TArray<USoundWave*>& Waves, const FAudioAnalysisSettings& Settings, const FDoneDelegate& Done, TFunction<void(const TArray<FAudioAnalysisReport>&)>&& Check)
	{
		WhenComplete(Start(Waves, Settings), Done, [this, Expected = Waves.Num(), Check = MoveTemp(Check)](UAudioAnalysisReportsResult& Result)
		{
			TestEqual(TEXT("Result error"), Result.Error, FString());
			if (TestEqual(TEXT("Number of reports"), Result.Value.Num(), Expected))
			{
				Check(Result.Value);
			}
		});
	}

	void AnalyzeOne(USoundWave* Wave, const FAudioAnalysisSettings& Settings, const FDoneDelegate& Done, TFunction<void(const FAudioAnalysisReport&)>&& Check)
	{
		if (!Wave)
		{
			Done.Execute();
			return;
		}
		Analyze({ Wave }, Settings, Done, [Check = MoveTemp(Check)](const TArray<FAudioAnalysisReport>& Reports)
		{
			Check(Reports[0]);
		});
	}

	void ExpectRaise(const TArray<USoundWave*>& Waves, const FAudioAnalysisSettings& Settings, const TArray<FString>& Expected)
	{
		AddExpectedMessagePlain(Expected[0], ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		UAudioAnalysisReportsResult* Result = nullptr;
		const FString Raised = CaptureErrors([this, &Result, &Waves, &Settings]()
		{
			Result = Subsystem->AnalyzeSoundWaves(Waves, Settings);
		});
		TestNull(TEXT("Result"), Result);
		for (const FString& Part : Expected)
		{
			TestTrue(FString::Printf(TEXT("'%s' contains '%s'"), *Raised, *Part), Raised.Contains(Part));
		}
	}

	void ExpectFloor(const TCHAR* What, float Value)
	{
		TestEqual(What, Value, FloorDb, 0.f);
	}

	void ExpectSilentChannel(const FAudioChannelAnalysis& Channel)
	{
		const FString Name = Channel.ChannelName.ToString();
		ExpectFloor(*(Name + TEXT(" integrated loudness")), Channel.IntegratedLoudnessLufs);
		ExpectFloor(*(Name + TEXT(" sample peak")), Channel.SamplePeakDb);
		ExpectFloor(*(Name + TEXT(" true peak")), Channel.TruePeakDb);
		ExpectFloor(*(Name + TEXT(" RMS")), Channel.RmsDb);
	}

	static constexpr float BakedToneAmplitude = 0.5f;

	USoundWave* ImportToneAfterSilence(float SilenceSeconds, float ToneSeconds)
	{
		const int32 SilenceFrames = FMath::RoundToInt32(SilenceSeconds * SampleRate);
		return ImportWave(1, SilenceSeconds + ToneSeconds, [SilenceFrames](int32 Frame, int32 Channel)
		{
			return Frame < SilenceFrames ? 0.f : Sine(Frame, 1000.0, BakedToneAmplitude);
		});
	}

	// Edits a wave the way set_editor_property does, which is what makes it bake its analysis.
	static void EditWave(USoundWave& Wave, FName PropertyName, TFunctionRef<void()> Edit)
	{
		FProperty* Property = FindFProperty<FProperty>(USoundWave::StaticClass(), PropertyName);
		Wave.PreEditChange(Property);
		Edit();
		FPropertyChangedEvent Event(Property);
		Wave.PostEditChangeProperty(Event);
	}

	static void EnableBakedEnvelope(USoundWave& Wave)
	{
		EditWave(Wave, GET_MEMBER_NAME_CHECKED(USoundWave, bEnableAmplitudeEnvelopeAnalysis), [&Wave]()
		{
			Wave.bEnableAmplitudeEnvelopeAnalysis = true;
		});
	}

	static void EnableBakedSpectrum(USoundWave& Wave, const TArray<float>& Frequencies)
	{
		EditWave(Wave, GET_MEMBER_NAME_CHECKED(USoundWave, FrequenciesToAnalyze), [&Wave, &Frequencies]()
		{
			Wave.FrequenciesToAnalyze = Frequencies;
		});
		EditWave(Wave, GET_MEMBER_NAME_CHECKED(USoundWave, bEnableBakedFFTAnalysis), [&Wave]()
		{
			Wave.bEnableBakedFFTAnalysis = true;
		});
	}

	USoundWave* ImportWaveWithBakedEnvelope(const FString& Folder = TestFolder)
	{
		USoundWave* Wave = ImportWave(1, 0.5f, [](int32 Frame, int32 Channel)
		{
			return Sine(Frame, 1000.0, BakedToneAmplitude);
		}, 0, Folder);
		if (Wave)
		{
			EnableBakedEnvelope(*Wave);
		}
		return Wave;
	}

	TArray<FSoundWaveBakedAnalysis> GetBaked(const TArray<USoundWave*>& Waves)
	{
		TArray<FSoundWaveBakedAnalysis> Analyses;
		const FString Raised = CaptureErrors([this, &Analyses, &Waves]()
		{
			Analyses = Subsystem->GetSoundWaveBakedAnalysis(Waves);
		});
		TestEqual(TEXT("Raised error"), Raised, FString());
		TestEqual(TEXT("Number of analyses"), Analyses.Num(), Waves.Num());
		return Analyses;
	}

	void ExpectBakedRaise(const TArray<USoundWave*>& Waves, const TArray<FString>& Expected)
	{
		AddExpectedMessagePlain(Expected[0], ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		TArray<FSoundWaveBakedAnalysis> Analyses;
		const FString Raised = CaptureErrors([this, &Analyses, &Waves]()
		{
			Analyses = Subsystem->GetSoundWaveBakedAnalysis(Waves);
		});
		TestTrue(TEXT("No analyses"), Analyses.IsEmpty());
		for (const FString& Part : Expected)
		{
			TestTrue(FString::Printf(TEXT("'%s' contains '%s'"), *Raised, *Part), Raised.Contains(Part));
		}
	}

END_DEFINE_SPEC(FAudioAnalysisSubsystemSpec)

void FAudioAnalysisSubsystemSpec::Define()
{
	BeforeEach([this]()
	{
		Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAudioAnalysisSubsystem>() : nullptr;
		TestNotNull(TEXT("Subsystem"), Subsystem);
	});

	AfterEach([this]()
	{
		TArray<UObject*> ToDelete;
		for (const TWeakObjectPtr<UObject>& Object : Created)
		{
			if (UObject* Live = Object.Get())
			{
				if (Live->IsAsset())
				{
					ToDelete.Add(Live);
				}
				else
				{
					Live->MarkAsGarbage();
				}
			}
		}
		// Deleting a wave races its async cook if that's still running, which the synchronous cases leave no time for.
		FAssetCompilingManager::Get().FinishCompilationForObjects(ToDelete);
		ObjectTools::ForceDeleteObjects(ToDelete, false /* bShowConfirmation */);
		Created.Reset();

		for (const FString& File : TempFiles)
		{
			IFileManager::Get().Delete(*File);
		}
		TempFiles.Reset();
	});

	Describe(TEXT("AnalyzeSoundWaves"), [this]()
	{
		LatentIt(TEXT("measures a 1 kHz sine at -20 dBFS"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Wave = ImportMonoSine(2.f);
			AnalyzeOne(Wave, FAudioAnalysisSettings(), Done, [this, Wave](const FAudioAnalysisReport& Report)
			{
				TestEqual(TEXT("Sound"), Report.Sound.Get(), static_cast<USoundBase*>(Wave));
				TestFalse(TEXT("Rendered"), Report.bRendered);
				TestEqual(TEXT("Sample rate"), Report.SampleRate, SampleRate);
				TestEqual(TEXT("Channels"), Report.NumChannels, 1);
				TestEqual(TEXT("Frames"), Report.NumFrames, 2 * SampleRate);
				TestEqual(TEXT("Duration"), Report.DurationSeconds, 2.f, 1e-4f);

				TestEqual(TEXT("Integrated loudness"), Report.IntegratedLoudnessLufs, SineLufs, LufsTolerance);
				TestEqual(TEXT("Integrated loudness matches the stored LUFS"), Report.IntegratedLoudnessLufs, Wave->LUFS, 1e-4f);
				TestEqual(TEXT("Ungated loudness"), Report.UngatedLoudnessLufs, SineLufs, LufsTolerance);
				TestEqual(TEXT("Max momentary loudness"), Report.MaxMomentaryLoudnessLufs, SineLufs, LufsTolerance);
				TestEqual(TEXT("Max short-term loudness of a sound under 3 s"), Report.MaxShortTermLoudnessLufs, Report.UngatedLoudnessLufs, 0.f);
				TestEqual(TEXT("Loudness range when not asked"), Report.LoudnessRangeLu, 0.f, 0.f);

				TestEqual(TEXT("Sample peak"), Report.SamplePeakDb, -20.f, 0.01f);
				TestEqual(TEXT("Sample peak matches the stored peak"), Report.SamplePeakDb, Wave->SamplePeakDB, 1e-4f);
				TestEqual(TEXT("True peak"), Report.TruePeakDb, -20.f, 0.1f);
				TestTrue(TEXT("True peak is at least the sample peak"), Report.TruePeakDb >= Report.SamplePeakDb);
				TestEqual(TEXT("RMS"), Report.RmsDb, -23.01f, 0.05f);

				TestFalse(TEXT("Silent"), Report.bIsSilent);
				TestTrue(TEXT("Leading silence"), Report.LeadingSilenceSeconds < 0.001f);
				TestTrue(TEXT("Trailing silence"), Report.TrailingSilenceSeconds < 0.001f);
				TestEqual(TEXT("Correlation of a mono sound"), Report.ChannelCorrelation, 0.f, 0.f);
				ExpectFloor(TEXT("Side to mid of a mono sound"), Report.SideToMidDb);

				TestTrue(TEXT("No onsets when not asked"), Report.OnsetTimesSeconds.IsEmpty() && Report.OnsetStrengths.IsEmpty());
				TestTrue(TEXT("No loudness curve when not asked"), Report.LoudnessCurve.IsEmpty());

				if (TestEqual(TEXT("Channel reports"), Report.Channels.Num(), 1))
				{
					const FAudioChannelAnalysis& Channel = Report.Channels[0];
					TestEqual(TEXT("Channel name"), Channel.ChannelName, FName(TEXT("Mono")));
					TestEqual(TEXT("Channel loudness"), Channel.IntegratedLoudnessLufs, Report.IntegratedLoudnessLufs, 1e-4f);
					TestEqual(TEXT("Channel sample peak"), Channel.SamplePeakDb, Report.SamplePeakDb, 0.f);
					TestEqual(TEXT("Channel true peak"), Channel.TruePeakDb, Report.TruePeakDb, 0.f);
					TestEqual(TEXT("Channel RMS"), Channel.RmsDb, Report.RmsDb, 1e-4f);
					TestEqual(TEXT("Channel DC offset"), Channel.DcOffset, 0.f, 1e-4f);
				}
			});
		});

		LatentIt(TEXT("measures after the transformations, as AnalyzeLoudness does"), [this](const FDoneDelegate& Done)
		{
			constexpr float GainDb = 6.f;
			USoundWave* Wave = ImportMonoSine(2.f);
			if (!Wave)
			{
				Done.Execute();
				return;
			}
			UAudioAnalysisSubsystemTestGain* Gain = NewObject<UAudioAnalysisSubsystemTestGain>(Wave);
			Gain->GainDb = GainDb;
			Wave->Transformations.Add(Gain);

			// UWaveformEditorSubsystem is in the WaveformEditor plugin, which depends on this one, so it's called by name.
			UClass* WaveformEditorSubsystemClass = FindObject<UClass>(nullptr, TEXT("/Script/WaveformEditor.WaveformEditorSubsystem"));
			UEditorSubsystem* WaveformEditorSubsystem = WaveformEditorSubsystemClass ? GEditor->GetEditorSubsystemBase(WaveformEditorSubsystemClass) : nullptr;
			UFunction* AnalyzeLoudness = WaveformEditorSubsystem ? WaveformEditorSubsystem->FindFunction(TEXT("AnalyzeLoudness")) : nullptr;
			if (TestNotNull(TEXT("UWaveformEditorSubsystem::AnalyzeLoudness"), AnalyzeLoudness))
			{
				struct
				{
					USoundWave* SoundWave = nullptr;
				} Params{ Wave };
				WaveformEditorSubsystem->ProcessEvent(AnalyzeLoudness, &Params);
			}

			AnalyzeOne(Wave, FAudioAnalysisSettings(), Done, [this, Wave](const FAudioAnalysisReport& Report)
			{
				TestEqual(TEXT("Integrated loudness"), Report.IntegratedLoudnessLufs, SineLufs + GainDb, LufsTolerance);
				TestEqual(TEXT("Sample peak"), Report.SamplePeakDb, -20.f + GainDb, 0.01f);
				TestEqual(TEXT("Integrated loudness matches what AnalyzeLoudness stored"), Report.IntegratedLoudnessLufs, Wave->LUFS, 1e-4f);
				TestEqual(TEXT("Sample peak matches what AnalyzeLoudness stored"), Report.SamplePeakDb, Wave->SamplePeakDB, 1e-4f);
			});
		});

		LatentIt(TEXT("fails the result naming a wave with fewer channels of data than it declares"), [this](const FDoneDelegate& Done)
		{
			// Four channels of data claiming six: the imported audio reads back at a six-channel stride with four channels listed.
			USoundWave* Damaged = ImportWave(4, 0.5f, [](int32 Frame, int32 Channel)
			{
				return Sine(Frame, 1000.f, SineAmplitude);
			}, MaskQuad);
			if (!Damaged)
			{
				Done.Execute();
				return;
			}
			Damaged->NumChannels = 6;

			WhenComplete(Start({ Damaged }, FAudioAnalysisSettings()), Done, [this, Damaged](UAudioAnalysisReportsResult& Result)
			{
				const FString Expected = FString::Printf(TEXT("AnalyzeSoundWaves: couldn't read the imported audio of '%s'"), *UE::Audio::EditorScripting::ToDisplayPath(Damaged));
				TestEqual(TEXT("Result error"), Result.Error, Expected);
				TestTrue(TEXT("No reports"), Result.Value.IsEmpty());
			});
		});

		LatentIt(TEXT("fails the result naming a wave whose transformations change its channel count"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Good = ImportMonoSine(0.5f);
			USoundWave* Changed = ImportWave(2, 0.5f, [](int32 Frame, int32 Channel)
			{
				return Sine(Frame, 1000.f, SineAmplitude);
			});
			if (!Good || !Changed)
			{
				Done.Execute();
				return;
			}
			Changed->Transformations.Add(NewObject<UAudioAnalysisSubsystemTestKeepFirstChannel>(Changed));

			WhenComplete(Start({ Good, Changed }, FAudioAnalysisSettings()), Done, [this, Changed](UAudioAnalysisReportsResult& Result)
			{
				const FString Expected = FString::Printf(
					TEXT("AnalyzeSoundWaves: the transformations of '%s' change the sample rate or channel count, which the cook doesn't support"),
					*UE::Audio::EditorScripting::ToDisplayPath(Changed));
				TestEqual(TEXT("Result error"), Result.Error, Expected);
				TestTrue(TEXT("No reports"), Result.Value.IsEmpty());
			});
		});

		LatentIt(TEXT("puts the true peak of a 45 degree fs/4 sine 3 dB over its sample peak"), [this](const FDoneDelegate& Done)
		{
			// Every sample lands at +-0.707 of the amplitude; the peaks fall halfway between samples.
			USoundWave* Wave = ImportWave(1, 1.f, [](int32 Frame, int32 Channel)
			{
				return Sine(Frame, SampleRate / 4.0, 0.5f, UE_DOUBLE_PI / 4.0);
			});
			AnalyzeOne(Wave, FAudioAnalysisSettings(), Done, [this](const FAudioAnalysisReport& Report)
			{
				TestEqual(TEXT("Sample peak"), Report.SamplePeakDb, -9.03f, 0.01f);
				TestEqual(TEXT("True peak"), Report.TruePeakDb, -6.02f, 0.3f);
			});
		});

		LatentIt(TEXT("measures a DC offset"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Wave = ImportWave(1, 1.f, [](int32 Frame, int32 Channel)
			{
				return 0.25f;
			});
			AnalyzeOne(Wave, FAudioAnalysisSettings(), Done, [this](const FAudioAnalysisReport& Report)
			{
				if (TestEqual(TEXT("Channel reports"), Report.Channels.Num(), 1))
				{
					TestEqual(TEXT("DC offset"), Report.Channels[0].DcOffset, 0.25f, 1e-4f);
				}
				TestEqual(TEXT("RMS"), Report.RmsDb, -12.04f, 0.01f);
				ExpectFloor(TEXT("Loop seam of a constant"), Report.LoopSeamJumpDb);
			});
		});

		LatentIt(TEXT("gives digital silence the floor value, not NaN or -inf"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Wave = ImportWave(2, 1.f, [](int32 Frame, int32 Channel)
			{
				return 0.f;
			});
			FAudioAnalysisSettings Settings;
			Settings.bAnalyzeLoudnessCurve = true;
			Settings.bAnalyzeLoudnessRange = true;
			AnalyzeOne(Wave, Settings, Done, [this](const FAudioAnalysisReport& Report)
			{
				TestTrue(TEXT("Silent"), Report.bIsSilent);
				TestEqual(TEXT("Leading silence"), Report.LeadingSilenceSeconds, Report.DurationSeconds, 0.f);
				TestEqual(TEXT("Trailing silence"), Report.TrailingSilenceSeconds, Report.DurationSeconds, 0.f);
				ExpectFloor(TEXT("Integrated loudness"), Report.IntegratedLoudnessLufs);
				ExpectFloor(TEXT("Ungated loudness"), Report.UngatedLoudnessLufs);
				ExpectFloor(TEXT("Max momentary loudness"), Report.MaxMomentaryLoudnessLufs);
				ExpectFloor(TEXT("Max short-term loudness"), Report.MaxShortTermLoudnessLufs);
				TestEqual(TEXT("Loudness range"), Report.LoudnessRangeLu, 0.f, 0.f);
				ExpectFloor(TEXT("Sample peak"), Report.SamplePeakDb);
				ExpectFloor(TEXT("True peak"), Report.TruePeakDb);
				ExpectFloor(TEXT("RMS"), Report.RmsDb);
				ExpectFloor(TEXT("Loop seam"), Report.LoopSeamJumpDb);
				ExpectFloor(TEXT("Side to mid"), Report.SideToMidDb);
				TestEqual(TEXT("Correlation"), Report.ChannelCorrelation, 0.f, 0.f);
				for (const FAudioChannelAnalysis& Channel : Report.Channels)
				{
					ExpectSilentChannel(Channel);
				}
				TestFalse(TEXT("Loudness curve has points"), Report.LoudnessCurve.IsEmpty());
				for (const FAudioLoudnessCurvePoint& Point : Report.LoudnessCurve)
				{
					ExpectFloor(TEXT("Curve momentary loudness"), Point.MomentaryLufs);
					ExpectFloor(TEXT("Curve short-term loudness"), Point.ShortTermLufs);
				}
			});
		});

		LatentIt(TEXT("reads identical channels as fake stereo"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Wave = ImportWave(2, 1.f, [](int32 Frame, int32 Channel)
			{
				return Sine(Frame, 1000.f, SineAmplitude);
			});
			AnalyzeOne(Wave, FAudioAnalysisSettings(), Done, [this](const FAudioAnalysisReport& Report)
			{
				TestEqual(TEXT("Correlation"), Report.ChannelCorrelation, 1.f, 1e-4f);
				ExpectFloor(TEXT("Side to mid"), Report.SideToMidDb);
				// Two equal channels add 3 dB over one.
				TestEqual(TEXT("Integrated loudness"), Report.IntegratedLoudnessLufs, SineLufs + 3.01f, LufsTolerance);
				if (TestEqual(TEXT("Channel reports"), Report.Channels.Num(), 2))
				{
					TestEqual(TEXT("Left name"), Report.Channels[0].ChannelName, FName(TEXT("FrontLeft")));
					TestEqual(TEXT("Right name"), Report.Channels[1].ChannelName, FName(TEXT("FrontRight")));
				}
			});
		});

		LatentIt(TEXT("reads opposite channels as all side"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Wave = ImportWave(2, 1.f, [](int32 Frame, int32 Channel)
			{
				// On the 16-bit grid first, so the stored right channel is exactly minus the left.
				const float Quantized = FMath::RoundToFloat(Sine(Frame, 1000.f, SineAmplitude) * 32768.f) / 32768.f;
				return Channel == 0 ? Quantized : -Quantized;
			});
			AnalyzeOne(Wave, FAudioAnalysisSettings(), Done, [this](const FAudioAnalysisReport& Report)
			{
				TestEqual(TEXT("Correlation"), Report.ChannelCorrelation, -1.f, 1e-4f);
				TestEqual(TEXT("Side to mid"), Report.SideToMidDb, -FloorDb, 0.f);
			});
		});

		LatentIt(TEXT("measures each channel of a six-channel sound"), [this](const FDoneDelegate& Done)
		{
			constexpr int32 CenterChannel = 2;
			USoundWave* Wave = ImportWave(6, 1.f, [](int32 Frame, int32 Channel)
			{
				return Channel == CenterChannel ? Sine(Frame, 1000.f, SineAmplitude) : 0.f;
			}, Mask5Point1);
			AnalyzeOne(Wave, FAudioAnalysisSettings(), Done, [this, Wave](const FAudioAnalysisReport& Report)
			{
				const TArray<FName> ExpectedNames = { TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("FrontCenter"), TEXT("LowFrequency"), TEXT("SideLeft"), TEXT("SideRight") };
				if (!TestEqual(TEXT("Channel reports"), Report.Channels.Num(), ExpectedNames.Num()))
				{
					return;
				}
				for (int32 Channel = 0; Channel < ExpectedNames.Num(); ++Channel)
				{
					TestEqual(FString::Printf(TEXT("Channel %d name"), Channel), Report.Channels[Channel].ChannelName, ExpectedNames[Channel]);
					if (Channel != CenterChannel)
					{
						ExpectSilentChannel(Report.Channels[Channel]);
					}
				}
				TestEqual(TEXT("Center loudness"), Report.Channels[CenterChannel].IntegratedLoudnessLufs, SineLufs, LufsTolerance);
				TestEqual(TEXT("Center sample peak"), Report.Channels[CenterChannel].SamplePeakDb, -20.f, 0.01f);
				TestEqual(TEXT("Center weighs 1"), Report.IntegratedLoudnessLufs, Report.Channels[CenterChannel].IntegratedLoudnessLufs, 0.01f);
				TestEqual(TEXT("Integrated loudness matches the stored LUFS"), Report.IntegratedLoudnessLufs, Wave->LUFS, 1e-4f);
			});
		});

		LatentIt(TEXT("weighs quad surround channels as surrounds, not as center and LFE"), [this](const FDoneDelegate& Done)
		{
			// Quad imports as FrontLeft, FrontRight, LeftSurround, RightSurround. The mixer's channel order would weigh
			// the fourth channel as LFE, which BS.1770 ignores.
			constexpr int32 RightSurroundChannel = 3;
			USoundWave* Wave = ImportWave(4, 1.f, [](int32 Frame, int32 Channel)
			{
				return Channel == RightSurroundChannel ? Sine(Frame, 1000.f, SineAmplitude) : 0.f;
			}, MaskQuad);
			AnalyzeOne(Wave, FAudioAnalysisSettings(), Done, [this](const FAudioAnalysisReport& Report)
			{
				if (!TestEqual(TEXT("Channel reports"), Report.Channels.Num(), 4))
				{
					return;
				}
				const FAudioChannelAnalysis& Surround = Report.Channels[RightSurroundChannel];
				TestEqual(TEXT("Surround name"), Surround.ChannelName, FName(TEXT("SideRight")));
				TestEqual(TEXT("Surround loudness"), Surround.IntegratedLoudnessLufs, SineLufs, LufsTolerance);
				// BS.1770 weighs surrounds by 1.41, +1.5 dB.
				TestEqual(TEXT("Surround weighs 1.41"), Report.IntegratedLoudnessLufs, Surround.IntegratedLoudnessLufs + 1.505f, 0.01f);
				TestEqual(TEXT("Ungated loudness"), Report.UngatedLoudnessLufs, Surround.IntegratedLoudnessLufs + 1.505f, 0.05f);
			});
		});

		LatentIt(TEXT("tells a clean loop from one with a click at the seam"), [this](const FDoneDelegate& Done)
		{
			// Exactly 1000 cycles, so the last frame leads smoothly back into the first.
			USoundWave* Clean = ImportMonoSine(1.f);
			// A quarter cycle more ends at the crest, a full-amplitude step away from the first frame.
			USoundWave* Click = ImportWave(1, 1.f + 0.25f / 1000.f, [](int32 Frame, int32 Channel)
			{
				return Sine(Frame, 1000.f, SineAmplitude);
			});
			if (!Clean || !Click)
			{
				Done.Execute();
				return;
			}
			Analyze({ Clean, Click }, FAudioAnalysisSettings(), Done, [this](const TArray<FAudioAnalysisReport>& Reports)
			{
				// A sine's step at a zero crossing is sqrt(2) times its RMS step.
				TestEqual(TEXT("Clean loop"), Reports[0].LoopSeamJumpDb, 3.01f, 0.5f);
				TestTrue(FString::Printf(TEXT("Click (%.1f dB) is over 15 dB"), Reports[1].LoopSeamJumpDb), Reports[1].LoopSeamJumpDb > 15.f);
			});
		});

		LatentIt(TEXT("gives a one-shot under 400 ms an ungated loudness only"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Wave = ImportMonoSine(0.2f);
			AnalyzeOne(Wave, FAudioAnalysisSettings(), Done, [this](const FAudioAnalysisReport& Report)
			{
				ExpectFloor(TEXT("Integrated loudness"), Report.IntegratedLoudnessLufs);
				ExpectFloor(TEXT("Max momentary loudness"), Report.MaxMomentaryLoudnessLufs);
				TestEqual(TEXT("Ungated loudness"), Report.UngatedLoudnessLufs, SineLufs, 0.3f);
				TestEqual(TEXT("Max short-term loudness"), Report.MaxShortTermLoudnessLufs, Report.UngatedLoudnessLufs, 0.f);
				TestEqual(TEXT("Sample peak"), Report.SamplePeakDb, -20.f, 0.01f);
			});
		});

		LatentIt(TEXT("measures leading and trailing silence"), [this](const FDoneDelegate& Done)
		{
			const int32 SoundStart = SampleRate / 4;
			const int32 SoundEnd = SampleRate * 3 / 4;
			USoundWave* Wave = ImportWave(1, 1.f, [SoundStart, SoundEnd](int32 Frame, int32 Channel)
			{
				// Starts at the crest so the first sound frame is above the threshold.
				return (Frame >= SoundStart && Frame < SoundEnd) ? Sine(Frame - SoundStart, 1000.f, SineAmplitude, UE_DOUBLE_HALF_PI) : 0.f;
			});
			AnalyzeOne(Wave, FAudioAnalysisSettings(), Done, [this](const FAudioAnalysisReport& Report)
			{
				TestFalse(TEXT("Silent"), Report.bIsSilent);
				TestEqual(TEXT("Leading silence"), Report.LeadingSilenceSeconds, 0.25f, 0.001f);
				TestEqual(TEXT("Trailing silence"), Report.TrailingSilenceSeconds, 0.25f, 0.001f);
			});
		});

		LatentIt(TEXT("fills the loudness curve at the asked interval"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Wave = ImportMonoSine(2.f);
			FAudioAnalysisSettings Settings;
			Settings.bAnalyzeLoudnessCurve = true;
			Settings.LoudnessCurveIntervalSeconds = 0.5f;
			AnalyzeOne(Wave, Settings, Done, [this](const FAudioAnalysisReport& Report)
			{
				if (!TestTrue(TEXT("Curve has several points"), Report.LoudnessCurve.Num() >= 3))
				{
					return;
				}
				for (int32 Index = 1; Index < Report.LoudnessCurve.Num(); ++Index)
				{
					TestEqual(TEXT("Point spacing"), Report.LoudnessCurve[Index].TimeSeconds - Report.LoudnessCurve[Index - 1].TimeSeconds, 0.5f, 0.01f);
					TestEqual(TEXT("Momentary loudness"), Report.LoudnessCurve[Index].MomentaryLufs, SineLufs, LufsTolerance);
				}
			});
		});

		LatentIt(TEXT("gives one curve point for an interval longer than the sound"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Wave = ImportMonoSine(2.f);
			FAudioAnalysisSettings Settings;
			Settings.bAnalyzeLoudnessCurve = true;
			// Far past what an int32 count of 0.1 s blocks can hold.
			Settings.LoudnessCurveIntervalSeconds = 1e12f;
			AnalyzeOne(Wave, Settings, Done, [this](const FAudioAnalysisReport& Report)
			{
				TestEqual(TEXT("Curve points"), Report.LoudnessCurve.Num(), 1);
			});
		});

		LatentIt(TEXT("measures the loudest 3 s window of a sound just over 3 s"), [this](const FDoneDelegate& Done)
		{
			// 3 s of steady sine then 0.3 s of silence: the loudest 3 s window is the sine, about 0.4 dB over the whole sound.
			USoundWave* Wave = ImportWave(1, 3.3f, [](int32 Frame, int32 Channel)
			{
				return Frame < 3 * SampleRate ? Sine(Frame, 1000.f, SineAmplitude) : 0.f;
			});
			AnalyzeOne(Wave, FAudioAnalysisSettings(), Done, [this](const FAudioAnalysisReport& Report)
			{
				TestEqual(TEXT("Max short-term loudness"), Report.MaxShortTermLoudnessLufs, Report.MaxMomentaryLoudnessLufs, 0.1f);
				TestTrue(FString::Printf(TEXT("Max short-term (%.2f) is over the ungated loudness (%.2f)"), Report.MaxShortTermLoudnessLufs, Report.UngatedLoudnessLufs),
					Report.MaxShortTermLoudnessLufs > Report.UngatedLoudnessLufs + 0.3f);
			});
		});

		LatentIt(TEXT("measures the loudness range of a 10 dB step"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Wave = ImportWave(1, 8.f, [](int32 Frame, int32 Channel)
			{
				const float Amplitude = Frame < 4 * SampleRate ? SineAmplitude : SineAmplitude / FMath::Sqrt(10.f);
				return Sine(Frame, 1000.f, Amplitude);
			});
			FAudioAnalysisSettings Settings;
			Settings.bAnalyzeLoudnessRange = true;
			AnalyzeOne(Wave, Settings, Done, [this](const FAudioAnalysisReport& Report)
			{
				TestTrue(FString::Printf(TEXT("Loudness range %.2f LU is about 10"), Report.LoudnessRangeLu), Report.LoudnessRangeLu > 9.f && Report.LoudnessRangeLu < 10.5f);
				TestEqual(TEXT("Max short-term loudness"), Report.MaxShortTermLoudnessLufs, SineLufs, LufsTolerance);
			});
		});

		LatentIt(TEXT("finds onsets"), [this](const FDoneDelegate& Done)
		{
			// 50 ms noise bursts at 0.5 s and 1.5 s.
			TSharedRef<FRandomStream> Random = MakeShared<FRandomStream>(1234);
			USoundWave* Wave = ImportWave(1, 2.f, [Random](int32 Frame, int32 Channel)
			{
				const float Seconds = static_cast<float>(Frame) / SampleRate;
				const bool bInBurst = FMath::Abs(Seconds - 0.525f) < 0.025f || FMath::Abs(Seconds - 1.525f) < 0.025f;
				return bInBurst ? Random->FRandRange(-0.5f, 0.5f) : 0.f;
			});
			FAudioAnalysisSettings Settings;
			Settings.bAnalyzeOnsets = true;
			AnalyzeOne(Wave, Settings, Done, [this](const FAudioAnalysisReport& Report)
			{
				TestEqual(TEXT("A strength per onset"), Report.OnsetStrengths.Num(), Report.OnsetTimesSeconds.Num());
				for (const float Expected : { 0.5f, 1.5f })
				{
					const bool bFound = Report.OnsetTimesSeconds.ContainsByPredicate([Expected](float Time)
					{
						return FMath::Abs(Time - Expected) < 0.05f;
					});
					TestTrue(FString::Printf(TEXT("Onset near %.1f s in [%s]"), Expected, *FString::JoinBy(Report.OnsetTimesSeconds, TEXT(", "), [](float Time) { return FString::SanitizeFloat(Time); })), bFound);
				}
			});
		});

		LatentIt(TEXT("returns reports in input order"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Quiet = ImportMonoSine(1.f, SineAmplitude / 10.f);
			USoundWave* Loud = ImportMonoSine(1.f);
			if (!Quiet || !Loud)
			{
				Done.Execute();
				return;
			}
			Analyze({ Loud, Quiet, Loud }, FAudioAnalysisSettings(), Done, [this, Quiet, Loud](const TArray<FAudioAnalysisReport>& Reports)
			{
				TestEqual(TEXT("First"), Reports[0].Sound.Get(), static_cast<USoundBase*>(Loud));
				TestEqual(TEXT("Second"), Reports[1].Sound.Get(), static_cast<USoundBase*>(Quiet));
				TestEqual(TEXT("Third"), Reports[2].Sound.Get(), static_cast<USoundBase*>(Loud));
				TestEqual(TEXT("Second is 20 dB quieter"), Reports[1].SamplePeakDb, Reports[0].SamplePeakDb - 20.f, 0.05f);
			});
		});

		LatentIt(TEXT("completes an empty batch with no reports"), [this](const FDoneDelegate& Done)
		{
			Analyze({}, FAudioAnalysisSettings(), Done, [](const TArray<FAudioAnalysisReport>& Reports)
			{
			});
		});

		LatentIt(TEXT("fails the result naming a wave whose imported audio cannot be read"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Good = ImportMonoSine(0.5f);
			// Claims more channels than its payload holds, so reading it back fails after the up-front checks pass.
			USoundWave* Broken = ImportMonoSine(0.5f);
			if (!Good || !Broken)
			{
				Done.Execute();
				return;
			}
			Broken->NumChannels = 3;
			Broken->ChannelOffsets.SetNumZeroed(SPEAKER_Count);
			Broken->ChannelSizes.SetNumZeroed(SPEAKER_Count);

			AddExpectedMessagePlain(TEXT("Failed to read wave data"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			WhenComplete(Start({ Good, Broken }, FAudioAnalysisSettings()), Done, [this, Broken](UAudioAnalysisReportsResult& Result)
			{
				const FString Expected = FString::Printf(TEXT("AnalyzeSoundWaves: couldn't read the imported audio of '%s'"), *UE::Audio::EditorScripting::ToDisplayPath(Broken));
				TestEqual(TEXT("Result error"), Result.Error, Expected);
				TestTrue(TEXT("No reports"), Result.Value.IsEmpty());
			});
		});

		LatentIt(TEXT("lets a completion listener start another analysis"), [this](const FDoneDelegate& Done)
		{
			// OnCompleted listeners run inside the subsystem's tick, so this starts a job while it ticks the others.
			USoundWave* Wave = ImportMonoSine(0.5f);
			UAudioAnalysisReportsResult* First = Wave ? Start({ Wave }, FAudioAnalysisSettings()) : nullptr;
			if (!First)
			{
				Done.Execute();
				return;
			}

			TSharedRef<TStrongObjectPtr<UAudioAnalysisReportsResult>> Second = MakeShared<TStrongObjectPtr<UAudioAnalysisReportsResult>>();
			UAudioAnalysisSubsystemTestListener* Listener = NewTransient<UAudioAnalysisSubsystemTestListener>();
			Listener->OnCompletedFunction = [this, Wave, Second](UAsyncFunctionResult*)
			{
				Second->Reset(Start({ Wave }, FAudioAnalysisSettings()));
			};
			First->OnCompleted.AddDynamic(Listener, &UAudioAnalysisSubsystemTestListener::HandleCompleted);

			const double Deadline = FPlatformTime::Seconds() + 10.0;
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[this, StrongFirst = TStrongObjectPtr<UAudioAnalysisReportsResult>(First), StrongListener = TStrongObjectPtr<UAudioAnalysisSubsystemTestListener>(Listener), Second, Done, Deadline](float)
				{
					const bool bSecondIsComplete = Second->IsValid() && (*Second)->bIsComplete;
					if (!bSecondIsComplete && FPlatformTime::Seconds() < Deadline)
					{
						return true;
					}

					TestTrue(TEXT("First completed"), StrongFirst->bIsComplete);
					TestEqual(TEXT("First error"), StrongFirst->Error, FString());
					if (TestTrue(TEXT("Second analysis completed"), bSecondIsComplete))
					{
						TestEqual(TEXT("Second error"), (*Second)->Error, FString());
						TestEqual(TEXT("Second reports"), (*Second)->Value.Num(), 1);
					}
					Done.Execute();
					return false;
				}));
		});

		It(TEXT("refuses new analysis while the editor shuts down"), [this]()
		{
			// A separate instance, so shutting it down leaves the editor's subsystem alone.
			UAudioAnalysisSubsystem* ShuttingDown = NewTransient<UAudioAnalysisSubsystem>();
			USoundWave* Wave = ImportMonoSine(0.5f);
			if (!Wave)
			{
				return;
			}

			// Restarts on every completion, the way a retry-on-failure handler would. Capped so the old unbounded drain
			// fails this test instead of hanging it.
			constexpr int32 MaxRestarts = 100;
			int32 NumRestarts = 0;
			FString RestartError;
			UAudioAnalysisSubsystemTestListener* Listener = NewTransient<UAudioAnalysisSubsystemTestListener>();
			Listener->OnCompletedFunction = [this, ShuttingDown, Wave, Listener, &NumRestarts, &RestartError](UAsyncFunctionResult*)
			{
				if (NumRestarts++ >= MaxRestarts)
				{
					return;
				}
				UAudioAnalysisReportsResult* Restarted = nullptr;
				RestartError = CaptureErrors([ShuttingDown, Wave, &Restarted]()
				{
					Restarted = ShuttingDown->AnalyzeSoundWaves({ Wave }, FAudioAnalysisSettings());
				});
				if (Restarted)
				{
					Restarted->OnCompleted.AddDynamic(Listener, &UAudioAnalysisSubsystemTestListener::HandleCompleted);
				}
			};

			UAudioAnalysisReportsResult* First = nullptr;
			CaptureErrors([ShuttingDown, Wave, &First]()
			{
				First = ShuttingDown->AnalyzeSoundWaves({ Wave }, FAudioAnalysisSettings());
			});
			if (!TestNotNull(TEXT("First result"), First))
			{
				return;
			}
			First->OnCompleted.AddDynamic(Listener, &UAudioAnalysisSubsystemTestListener::HandleCompleted);

			AddExpectedMessagePlain(TEXT("AnalyzeSoundWaves: the editor is shutting down"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			ShuttingDown->Deinitialize();

			TestEqual(TEXT("First error"), First->Error, FString(TEXT("AnalyzeSoundWaves: the editor shut down before analysis finished")));
			TestEqual(TEXT("Restarts attempted"), NumRestarts, 1);
			TestTrue(FString::Printf(TEXT("'%s' says the editor is shutting down"), *RestartError), RestartError.Contains(TEXT("AnalyzeSoundWaves: the editor is shutting down")));
		});

		LatentIt(TEXT("completes a canceled call with an error"), [this](const FDoneDelegate& Done)
		{
			USoundWave* Wave = ImportMonoSine(1.f);
			UAudioAnalysisReportsResult* Result = Wave ? Start({ Wave }, FAudioAnalysisSettings()) : nullptr;
			if (Result)
			{
				// As the MCP dispatcher does; canceled before the subsystem's first tick picks the call up.
				UE::AsyncFunctionResult::FCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
				Result->SetToolCallContext(UE::AsyncFunctionResult::FAsyncFunctionResultContext{ .CancellationToken = Source });
				Source->Cancel();
			}
			WhenComplete(Result, Done, [this](UAudioAnalysisReportsResult& CanceledResult)
			{
				TestEqual(TEXT("Result error"), CanceledResult.Error, FString(TEXT("AnalyzeSoundWaves: canceled")));
				TestTrue(TEXT("No reports"), CanceledResult.Value.IsEmpty());
			});
		});

		It(TEXT("raises for None, naming its index"), [this]()
		{
			ExpectRaise({ ImportMonoSine(0.5f), nullptr }, FAudioAnalysisSettings(), { TEXT("AnalyzeSoundWaves: Waves[1] must not be None") });
		});

		It(TEXT("raises for a procedural wave"), [this]()
		{
			USoundWaveProcedural* Procedural = NewTransient<USoundWaveProcedural>();
			ExpectRaise({ Procedural }, FAudioAnalysisSettings(), { FString::Printf(TEXT("AnalyzeSoundWaves: '%s' is procedural, so it has no imported audio"), *UE::Audio::EditorScripting::ToDisplayPath(Procedural)) });
		});

		It(TEXT("raises for a wave with no imported audio"), [this]()
		{
			USoundWave* Empty = NewTransient<USoundWave>();
			ExpectRaise({ Empty }, FAudioAnalysisSettings(), { FString::Printf(TEXT("AnalyzeSoundWaves: '%s' has no imported audio"), *UE::Audio::EditorScripting::ToDisplayPath(Empty)) });
		});

		It(TEXT("raises for a wave in a folder the user cannot see"), [this]()
		{
			const FString HiddenFolder = TestFolder / TEXT("Hidden");
			USoundWave* Hidden = ImportWave(1, 0.5f, [](int32 Frame, int32 Channel)
			{
				return Sine(Frame, 1000.f, SineAmplitude);
			}, 0, HiddenFolder);
			if (!Hidden)
			{
				return;
			}

			const FName Owner(TEXT("AudioAnalysisSubsystemSpec"));
			const TSharedRef<FPathPermissionList>& Folders = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get().GetFolderPermissionList();
			Folders->AddDenyListItem(Owner, HiddenFolder);
			ON_SCOPE_EXIT
			{
				Folders->UnregisterOwner(Owner);
			};

			ExpectRaise({ Hidden }, FAudioAnalysisSettings(), { FString::Printf(TEXT("AnalyzeSoundWaves: '%s' is not accessible"), *UE::Audio::EditorScripting::ToDisplayPath(Hidden)) });
		});

		It(TEXT("raises for an infinite loudness curve interval"), [this]()
		{
			FAudioAnalysisSettings Settings;
			Settings.bAnalyzeLoudnessCurve = true;
			Settings.LoudnessCurveIntervalSeconds = std::numeric_limits<float>::infinity();
			ExpectRaise({ ImportMonoSine(0.5f) }, Settings, { TEXT("AnalyzeSoundWaves: LoudnessCurveIntervalSeconds must be finite and at least 0.1, not inf") });
		});

		for (const TPair<const TCHAR*, float>& Threshold : TArray<TPair<const TCHAR*, float>>{
			{ TEXT("NaN"), std::numeric_limits<float>::quiet_NaN() },
			{ TEXT("infinity"), std::numeric_limits<float>::infinity() },
			{ TEXT("minus infinity"), -std::numeric_limits<float>::infinity() },
			{ TEXT("a level over full scale"), 1.f } })
		{
			It(FString::Printf(TEXT("raises for a silence threshold of %s"), Threshold.Key), [this, Value = Threshold.Value]()
			{
				FAudioAnalysisSettings Settings;
				Settings.SilenceThresholdDb = Value;
				ExpectRaise({ ImportMonoSine(0.5f) }, Settings, { TEXT("AnalyzeSoundWaves: SilenceThresholdDb must be a finite dBFS level of at most 0, not ") });
			});
		}

		It(TEXT("raises once, naming every bad entry, before doing any work"), [this]()
		{
			USoundWaveProcedural* Procedural = NewTransient<USoundWaveProcedural>();
			FAudioAnalysisSettings Settings;
			Settings.bAnalyzeLoudnessCurve = true;
			Settings.LoudnessCurveIntervalSeconds = 0.05f;
			ExpectRaise({ nullptr, ImportMonoSine(0.5f), Procedural }, Settings, {
				TEXT("AnalyzeSoundWaves: LoudnessCurveIntervalSeconds must be finite and at least 0.1, not 0.05"),
				TEXT("; Waves[0] must not be None; "),
				FString::Printf(TEXT("'%s' is procedural"), *UE::Audio::EditorScripting::ToDisplayPath(Procedural))
			});
		});
	});

	Describe(TEXT("GetSoundWaveBakedAnalysis"), [this]()
	{
		It(TEXT("returns the envelope the wave baked"), [this]()
		{
			USoundWave* Wave = ImportToneAfterSilence(0.25f, 0.75f);
			if (!Wave)
			{
				return;
			}
			EnableBakedEnvelope(*Wave);

			const TArray<FSoundWaveBakedAnalysis> Analyses = GetBaked({ Wave });
			if (Analyses.Num() != 1)
			{
				return;
			}
			const FSoundWaveBakedAnalysis& Analysis = Analyses[0];
			TestEqual(TEXT("Sound wave"), Analysis.SoundWave.Get(), Wave);
			TestTrue(TEXT("No spectrum with FFT baking off"), Analysis.Spectrum.IsEmpty() && Analysis.FrequenciesHz.IsEmpty());

			const TArray<FSoundWaveEnvelopeTimeData>& Baked = Wave->CookedEnvelopeTimeData;
			const int32 FrameSize = Wave->EnvelopeFollowerFrameSize;
			const int32 ExpectedPoints = FMath::DivideAndRoundUp(SampleRate, FrameSize);
			if (!TestEqual(TEXT("Baked points"), Baked.Num(), ExpectedPoints) || !TestEqual(TEXT("Envelope points"), Analysis.Envelope.Num(), ExpectedPoints))
			{
				return;
			}

			bool bMatchesBakedData = true;
			for (int32 Index = 0; Index < ExpectedPoints; ++Index)
			{
				bMatchesBakedData &= Analysis.Envelope[Index].TimeSeconds == Baked[Index].TimeSec && Analysis.Envelope[Index].Amplitude == Baked[Index].Amplitude;
			}
			TestTrue(TEXT("Envelope is the baked data"), bMatchesBakedData);

			auto PointAt = [&Analysis, FrameSize](float Seconds)
			{
				return Analysis.Envelope[FMath::FloorToInt32(Seconds * SampleRate / FrameSize)];
			};
			TestEqual(TEXT("First point time"), Analysis.Envelope[0].TimeSeconds, 0.f, 0.f);
			TestEqual(TEXT("Point spacing"), Analysis.Envelope[1].TimeSeconds, static_cast<float>(FrameSize) / SampleRate, 1e-6f);
			TestTrue(TEXT("Silent before the tone"), PointAt(0.2f).Amplitude < 1e-3f);
			TestTrue(TEXT("Follows the tone's peak"), PointAt(0.75f).Amplitude > 0.4f && PointAt(0.75f).Amplitude <= BakedToneAmplitude + 1e-3f);
		});

		It(TEXT("returns the spectrum the wave baked at its FrequenciesToAnalyze"), [this]()
		{
			USoundWave* Wave = ImportToneAfterSilence(0.f, 1.f);
			if (!Wave)
			{
				return;
			}
			const TArray<float> Frequencies = { 250.f, 1000.f, 4000.f };
			EnableBakedSpectrum(*Wave, Frequencies);

			const TArray<FSoundWaveBakedAnalysis> Analyses = GetBaked({ Wave });
			if (Analyses.Num() != 1)
			{
				return;
			}
			const FSoundWaveBakedAnalysis& Analysis = Analyses[0];
			TestTrue(TEXT("Frequencies"), Analysis.FrequenciesHz == Frequencies);
			TestTrue(TEXT("No envelope with envelope baking off"), Analysis.Envelope.IsEmpty());

			// The bake measures each whole block of FFTAnalysisFrameSize frames.
			const TArray<FSoundWaveSpectralTimeData>& Baked = Wave->CookedSpectralTimeData;
			const int32 FrameSize = Wave->FFTAnalysisFrameSize;
			const int32 ExpectedFrames = SampleRate / FrameSize;
			if (!TestEqual(TEXT("Baked frames"), Baked.Num(), ExpectedFrames) || !TestEqual(TEXT("Spectrum frames"), Analysis.Spectrum.Num(), ExpectedFrames))
			{
				return;
			}

			bool bMatchesBakedData = true;
			float MaxNormalizedMagnitude = 0.f;
			for (int32 Index = 0; Index < ExpectedFrames; ++Index)
			{
				const FSoundWaveBakedSpectrumFrame& Frame = Analysis.Spectrum[Index];
				bMatchesBakedData &= Frame.TimeSeconds == Baked[Index].TimeSec
					&& Frame.Magnitudes.Num() == Frequencies.Num()
					&& Frame.NormalizedMagnitudes.Num() == Frequencies.Num();
				for (int32 Band = 0; bMatchesBakedData && Band < Frequencies.Num(); ++Band)
				{
					bMatchesBakedData &= Frame.Magnitudes[Band] == Baked[Index].Data[Band].Magnitude
						&& Frame.NormalizedMagnitudes[Band] == Baked[Index].Data[Band].NormalizedMagnitude;
					MaxNormalizedMagnitude = FMath::Max(MaxNormalizedMagnitude, Frame.NormalizedMagnitudes[Band]);
				}
			}
			if (!TestTrue(TEXT("Spectrum is the baked data"), bMatchesBakedData))
			{
				return;
			}

			TestEqual(TEXT("Second frame time"), Analysis.Spectrum[1].TimeSeconds, static_cast<float>(FrameSize) / SampleRate, 1e-6f);
			TestEqual(TEXT("Largest normalized magnitude"), MaxNormalizedMagnitude, 1.f, 0.f);
			const TArray<float>& Last = Analysis.Spectrum.Last().Magnitudes;
			TestTrue(TEXT("The tone's band dominates"), Last[1] > 10.f * FMath::Max(Last[0], Last[2]));
		});

		It(TEXT("returns an empty spectrum for a sound shorter than one FFT block"), [this]()
		{
			USoundWave* Wave = ImportToneAfterSilence(0.f, 0.01f);
			if (!Wave)
			{
				return;
			}
			EnableBakedEnvelope(*Wave);
			EnableBakedSpectrum(*Wave, { 1000.f });

			const TArray<FSoundWaveBakedAnalysis> Analyses = GetBaked({ Wave });
			if (Analyses.Num() == 1)
			{
				TestTrue(TEXT("Frequencies"), Analyses[0].FrequenciesHz == TArray<float>{ 1000.f });
				TestTrue(TEXT("No spectrum"), Analyses[0].Spectrum.IsEmpty());
				TestEqual(TEXT("Envelope points"), Analyses[0].Envelope.Num(), 1);
			}
		});

		It(TEXT("returns analyses in input order"), [this]()
		{
			USoundWave* WithEnvelope = ImportWaveWithBakedEnvelope();
			USoundWave* WithSpectrum = ImportToneAfterSilence(0.f, 0.5f);
			if (!WithEnvelope || !WithSpectrum)
			{
				return;
			}
			EnableBakedSpectrum(*WithSpectrum, { 1000.f });

			const TArray<FSoundWaveBakedAnalysis> Analyses = GetBaked({ WithSpectrum, WithEnvelope });
			if (Analyses.Num() == 2)
			{
				TestEqual(TEXT("First"), Analyses[0].SoundWave.Get(), WithSpectrum);
				TestTrue(TEXT("First has a spectrum only"), !Analyses[0].Spectrum.IsEmpty() && Analyses[0].Envelope.IsEmpty());
				TestEqual(TEXT("Second"), Analyses[1].SoundWave.Get(), WithEnvelope);
				TestTrue(TEXT("Second has an envelope only"), Analyses[1].Spectrum.IsEmpty() && !Analyses[1].Envelope.IsEmpty());
			}
		});

		It(TEXT("returns nothing for an empty batch"), [this]()
		{
			TestTrue(TEXT("No analyses"), GetBaked({}).IsEmpty());
		});

		It(TEXT("raises for None, naming its index"), [this]()
		{
			ExpectBakedRaise({ ImportWaveWithBakedEnvelope(), nullptr }, { TEXT("GetSoundWaveBakedAnalysis: Waves[1] must not be None") });
		});

		It(TEXT("raises for a wave in a folder the user cannot see"), [this]()
		{
			const FString HiddenFolder = TestFolder / TEXT("Hidden");
			USoundWave* Hidden = ImportWaveWithBakedEnvelope(HiddenFolder);
			if (!Hidden)
			{
				return;
			}

			const FName Owner(TEXT("AudioAnalysisSubsystemSpec"));
			const TSharedRef<FPathPermissionList>& Folders = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get().GetFolderPermissionList();
			Folders->AddDenyListItem(Owner, HiddenFolder);
			ON_SCOPE_EXIT
			{
				Folders->UnregisterOwner(Owner);
			};

			ExpectBakedRaise({ Hidden }, { FString::Printf(TEXT("GetSoundWaveBakedAnalysis: '%s' is not accessible"), *UE::Audio::EditorScripting::ToDisplayPath(Hidden)) });
		});

		It(TEXT("raises for a wave with neither analysis enabled"), [this]()
		{
			USoundWave* Wave = ImportMonoSine(0.5f);
			ExpectBakedRaise({ Wave }, { FString::Printf(TEXT("GetSoundWaveBakedAnalysis: '%s' has neither bEnableBakedFFTAnalysis nor bEnableAmplitudeEnvelopeAnalysis set"), *UE::Audio::EditorScripting::ToDisplayPath(Wave)) });
		});

		It(TEXT("raises for FFT baking with no frequencies to analyze"), [this]()
		{
			USoundWave* Wave = ImportMonoSine(0.5f);
			if (!Wave)
			{
				return;
			}
			AddExpectedMessagePlain(TEXT("had baked FFT analysis enabled without specifying any frequencies to analyze"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			EnableBakedSpectrum(*Wave, {});
			ExpectBakedRaise({ Wave }, { FString::Printf(TEXT("GetSoundWaveBakedAnalysis: '%s' has bEnableBakedFFTAnalysis set but no FrequenciesToAnalyze"), *UE::Audio::EditorScripting::ToDisplayPath(Wave)) });
		});

		It(TEXT("raises for a wave with more than two channels, which the bake skips"), [this]()
		{
			USoundWave* Wave = ImportWave(6, 0.5f, [](int32 Frame, int32 Channel)
			{
				return Sine(Frame, 1000.0, BakedToneAmplitude);
			}, Mask5Point1);
			if (!Wave)
			{
				return;
			}
			AddExpectedMessagePlain(TEXT("Baking envelope analysis is not currently supported"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			EnableBakedEnvelope(*Wave);
			ExpectBakedRaise({ Wave }, { FString::Printf(TEXT("GetSoundWaveBakedAnalysis: '%s' has 6 channels, and baked analysis supports at most 2"), *UE::Audio::EditorScripting::ToDisplayPath(Wave)) });
		});

		It(TEXT("raises for a wave with no imported audio to bake from"), [this]()
		{
			USoundWave* Wave = NewTransient<USoundWave>();
			Wave->bEnableAmplitudeEnvelopeAnalysis = true;
			ExpectBakedRaise({ Wave }, { FString::Printf(TEXT("GetSoundWaveBakedAnalysis: '%s' has no imported audio to bake analysis from"), *UE::Audio::EditorScripting::ToDisplayPath(Wave)) });
		});

		It(TEXT("raises for an envelope enabled without the edit path, so never baked"), [this]()
		{
			USoundWave* Wave = ImportMonoSine(0.5f);
			if (!Wave)
			{
				return;
			}
			Wave->bEnableAmplitudeEnvelopeAnalysis = true;
			ExpectBakedRaise({ Wave }, { FString::Printf(
				TEXT("GetSoundWaveBakedAnalysis: '%s' has bEnableAmplitudeEnvelopeAnalysis set but no baked envelope; setting any of its analysis properties with set_editor_property bakes it (with notify_mode ALWAYS if the value is unchanged)"),
				*UE::Audio::EditorScripting::ToDisplayPath(Wave)) });
		});

		It(TEXT("raises for FFT baking enabled without the edit path, so never baked"), [this]()
		{
			USoundWave* Wave = ImportMonoSine(0.5f);
			if (!Wave)
			{
				return;
			}
			Wave->FrequenciesToAnalyze = { 1000.f };
			Wave->bEnableBakedFFTAnalysis = true;
			ExpectBakedRaise({ Wave }, { FString::Printf(TEXT("GetSoundWaveBakedAnalysis: '%s' has bEnableBakedFFTAnalysis set but no baked spectrum; "), *UE::Audio::EditorScripting::ToDisplayPath(Wave)) });
		});

		It(TEXT("raises for a never baked spectrum when a trim made the wave shorter than one FFT block"), [this]()
		{
			USoundWave* Wave = ImportMonoSine(0.5f);
			if (!Wave)
			{
				return;
			}
			Wave->FrequenciesToAnalyze = { 1000.f };
			Wave->bEnableBakedFFTAnalysis = true;
			// A trim shortens Duration, but the bake reads the whole imported audio.
			Wave->Duration = 0.01f;
			ExpectBakedRaise({ Wave }, { FString::Printf(TEXT("GetSoundWaveBakedAnalysis: '%s' has bEnableBakedFFTAnalysis set but no baked spectrum; "), *UE::Audio::EditorScripting::ToDisplayPath(Wave)) });
		});

		It(TEXT("raises for an enabled analysis whose imported audio cannot be read to bake it"), [this]()
		{
			USoundWave* Wave = ImportMonoSine(0.5f);
			// Claims more channels than its payload holds, so reading it back fails.
			USoundWave* Unreadable = ImportMonoSine(0.5f);
			if (!Wave || !Unreadable)
			{
				return;
			}
			Unreadable->NumChannels = 3;
			Unreadable->ChannelOffsets.SetNumZeroed(SPEAKER_Count);
			Unreadable->ChannelSizes.SetNumZeroed(SPEAKER_Count);
			Wave->OverrideSoundToUseForAnalysis = Unreadable;
			Wave->FrequenciesToAnalyze = { 1000.f };
			Wave->bEnableBakedFFTAnalysis = true;

			AddExpectedMessagePlain(TEXT("Failed to read wave data"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			ExpectBakedRaise({ Wave }, { FString::Printf(
				TEXT("GetSoundWaveBakedAnalysis: '%s' has nothing baked for an enabled analysis, and its imported audio can't be read to bake it"),
				*UE::Audio::EditorScripting::ToDisplayPath(Wave)) });
		});

		It(TEXT("raises for a spectrum baked before FrequenciesToAnalyze changed"), [this]()
		{
			USoundWave* Wave = ImportToneAfterSilence(0.f, 0.5f);
			if (!Wave)
			{
				return;
			}
			EnableBakedSpectrum(*Wave, { 250.f, 1000.f });
			Wave->FrequenciesToAnalyze.Add(4000.f);
			ExpectBakedRaise({ Wave }, { FString::Printf(TEXT("GetSoundWaveBakedAnalysis: the baked spectrum of '%s' doesn't match its 3 FrequenciesToAnalyze; "), *UE::Audio::EditorScripting::ToDisplayPath(Wave)) });
		});

		It(TEXT("raises once, naming every bad entry"), [this]()
		{
			USoundWave* Wave = ImportMonoSine(0.5f);
			ExpectBakedRaise({ nullptr, Wave }, {
				TEXT("GetSoundWaveBakedAnalysis: Waves[0] must not be None; "),
				FString::Printf(TEXT("'%s' has neither bEnableBakedFFTAnalysis nor bEnableAmplitudeEnvelopeAnalysis set"), *UE::Audio::EditorScripting::ToDisplayPath(Wave))
			});
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
