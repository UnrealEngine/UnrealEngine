// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioAnalysisSubsystem.h"

#include <atomic>

#include "Algo/Transform.h"
#include "Async/TaskGraphInterfaces.h"
#include "AudioAnalysisMeasurements.h"
#include "AudioEditorScriptingUtils.h"
#include "DSP/FloatArrayMath.h"
#include "HAL/PlatformTime.h"
#include "IWaveformTransformation.h"
#include "LKFSNRTFactory.h"
#include "OnsetNRT.h"
#include "OnsetNRTFactory.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "Tasks/Task.h"
#include "UObject/StrongObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioAnalysisSubsystem)

namespace Audio::AnalysisSubsystem
{
	namespace Private
	{
		const TCHAR* const AnalyzeSoundWavesName = TEXT("AnalyzeSoundWaves");
		const TCHAR* const GetSoundWaveBakedAnalysisName = TEXT("GetSoundWaveBakedAnalysis");

		// Game-thread time a job may spend per tick reading imported audio, which can block on loading the payload.
		constexpr double ReadBudgetSeconds = 0.005;

		const TCHAR* const RebakeHint = TEXT("setting any of its analysis properties with set_editor_property bakes it (with notify_mode ALWAYS if the value is unchanged)");
	}

	// The wave whose imported audio the bake reads.
	const USoundWave& GetBakeSource(const USoundWave& Wave)
	{
		return Wave.OverrideSoundToUseForAnalysis ? *Wave.OverrideSoundToUseForAnalysis : Wave;
	}

	// Frames of imported audio the bake reads, all of it (the bake ignores transformations), or INDEX_NONE if it can't be
	// read, as when a virtualized payload can't be fetched.
	int32 GetNumBakeSourceFrames(const USoundWave& Wave)
	{
		TArray<uint8> Pcm16;
		uint32 SampleRate = 0;
		uint16 NumChannels = 0;
		if (!GetBakeSource(Wave).GetImportedSoundWaveData(Pcm16, SampleRate, NumChannels) || SampleRate == 0 || NumChannels == 0)
		{
			return INDEX_NONE;
		}
		return Pcm16.Num() / (static_cast<int32>(sizeof(int16)) * NumChannels);
	}

	// Adds why an enabled baked analysis of Wave can't be read. The bake itself only logs these cases and leaves the data
	// empty, and data can be missing or stale if a setting changed without the edit path.
	void AddBakedAnalysisProblems(const USoundWave& Wave, TArray<FString>& OutProblems)
	{
		using namespace UE::Audio::EditorScripting;

		const FString Path = ToDisplayPath(&Wave);
		const bool bSpectrumEnabled = Wave.bEnableBakedFFTAnalysis;
		const bool bEnvelopeEnabled = Wave.bEnableAmplitudeEnvelopeAnalysis;
		if (!bSpectrumEnabled && !bEnvelopeEnabled)
		{
			OutProblems.Add(FString::Printf(TEXT("'%s' has neither bEnableBakedFFTAnalysis nor bEnableAmplitudeEnvelopeAnalysis set"), *Path));
			return;
		}

		const int32 NumBands = Wave.FrequenciesToAnalyze.Num();
		const bool bSpectrumMissing = bSpectrumEnabled && Wave.CookedSpectralTimeData.IsEmpty();
		const bool bEnvelopeMissing = bEnvelopeEnabled && Wave.CookedEnvelopeTimeData.IsEmpty();
		int32 NumSourceFrames = 0;
		if (bSpectrumMissing || bEnvelopeMissing)
		{
			if (!Wave.ChannelSizes.IsEmpty())
			{
				OutProblems.Add(FString::Printf(TEXT("'%s' has %d channels, and baked analysis supports at most 2"), *Path, Wave.NumChannels));
				return;
			}
			if (!GetBakeSource(Wave).RawData.HasPayloadData())
			{
				OutProblems.Add(FString::Printf(TEXT("'%s' has no imported audio to bake analysis from"), *Path));
				return;
			}
			// Empty data is correct for audio too short to bake, so measure what the bake would read. The wave's Duration
			// can't stand in: it reflects trims, and the bake reads the untrimmed import.
			if ((bSpectrumMissing && NumBands > 0) || bEnvelopeMissing)
			{
				NumSourceFrames = GetNumBakeSourceFrames(Wave);
				if (NumSourceFrames == INDEX_NONE)
				{
					OutProblems.Add(FString::Printf(TEXT("'%s' has nothing baked for an enabled analysis, and its imported audio can't be read to bake it"), *Path));
					return;
				}
			}
		}

		if (bSpectrumEnabled)
		{
			if (NumBands == 0)
			{
				OutProblems.Add(FString::Printf(TEXT("'%s' has bEnableBakedFFTAnalysis set but no FrequenciesToAnalyze"), *Path));
			}
			// The bake measures only whole FFTAnalysisFrameSize blocks, so a shorter sound correctly has no spectrum.
			else if (bSpectrumMissing && NumSourceFrames >= Wave.FFTAnalysisFrameSize)
			{
				OutProblems.Add(FString::Printf(TEXT("'%s' has bEnableBakedFFTAnalysis set but no baked spectrum; %s"), *Path, Private::RebakeHint));
			}
			else if (Wave.CookedSpectralTimeData.ContainsByPredicate([NumBands](const FSoundWaveSpectralTimeData& Frame) { return Frame.Data.Num() != NumBands; }))
			{
				OutProblems.Add(FString::Printf(TEXT("the baked spectrum of '%s' doesn't match its %d FrequenciesToAnalyze; %s"), *Path, NumBands, Private::RebakeHint));
			}
		}

		// The envelope bake takes a point at frame 0, so only audio with no frames correctly has no envelope.
		if (bEnvelopeMissing && NumSourceFrames > 0)
		{
			OutProblems.Add(FString::Printf(TEXT("'%s' has bEnableAmplitudeEnvelopeAnalysis set but no baked envelope; %s"), *Path, Private::RebakeHint));
		}
	}

	FSoundWaveBakedAnalysis MakeBakedAnalysis(USoundWave& Wave)
	{
		FSoundWaveBakedAnalysis Analysis;
		Analysis.SoundWave = &Wave;
		if (Wave.bEnableBakedFFTAnalysis)
		{
			Analysis.FrequenciesHz = Wave.FrequenciesToAnalyze;
			Algo::Transform(Wave.CookedSpectralTimeData, Analysis.Spectrum, [](const FSoundWaveSpectralTimeData& Baked)
			{
				FSoundWaveBakedSpectrumFrame Frame;
				Frame.TimeSeconds = Baked.TimeSec;
				Algo::Transform(Baked.Data, Frame.Magnitudes, &FSoundWaveSpectralDataEntry::Magnitude);
				Algo::Transform(Baked.Data, Frame.NormalizedMagnitudes, &FSoundWaveSpectralDataEntry::NormalizedMagnitude);
				return Frame;
			});
		}
		if (Wave.bEnableAmplitudeEnvelopeAnalysis)
		{
			Algo::Transform(Wave.CookedEnvelopeTimeData, Analysis.Envelope, [](const FSoundWaveEnvelopeTimeData& Baked)
			{
				FSoundWaveBakedEnvelopePoint Point;
				Point.TimeSeconds = Baked.TimeSec;
				Point.Amplitude = Baked.Amplitude;
				return Point;
			});
		}
		return Analysis;
	}

	// One wave's audio and report, shared with the task that analyzes it.
	struct FWaveAnalysis
	{
		TArray<uint8> Pcm16;
		float SampleRate = 0.f;
		TArray<EAudioSpeakers> ChannelOrder;
		TOptional<FOnsetNRTSettings> OnsetSettings;
		TArray<FTransformationPtr> Transformations;
		FAudioAnalysisReport Report;
		bool bAnalyzed = false;
		bool bTransformationsChangeFormat = false;
	};

	// For more than two channels, GetImportedSoundWaveData interleaves at the wave's NumChannels stride but lists only the
	// channels that have data, so a channel missing from a damaged import would misalign every channel after it.
	bool HasMissingChannels(const USoundWave& Wave, TConstArrayView<EAudioSpeakers> ChannelOrder)
	{
		return Wave.NumChannels > 2 && ChannelOrder.Num() != Wave.NumChannels;
	}

	// Runs the wave's transformations the way the cook does, so the measurement is of what cooks and plays. Returns false
	// if they change the sample rate or channel count, which the cook doesn't support.
	bool ApplyTransformations(FWaveAnalysis& Analysis, FAlignedFloatBuffer& InOutSamples)
	{
		FWaveformTransformationWaveInfo TransformationInfo;
		TransformationInfo.Audio = &InOutSamples;
		TransformationInfo.NumChannels = Analysis.ChannelOrder.Num();
		TransformationInfo.SampleRate = Analysis.SampleRate;
		for (const FTransformationPtr& Transformation : Analysis.Transformations)
		{
			if (Transformation)
			{
				Transformation->ProcessAudio(TransformationInfo);
			}
		}
		return TransformationInfo.NumChannels == Analysis.ChannelOrder.Num() && TransformationInfo.SampleRate == Analysis.SampleRate;
	}

	class FAnalyzeSoundWavesJob
	{
	public:
		FAnalyzeSoundWavesJob(UAudioAnalysisReportsResult* InResult, const TArray<USoundWave*>& InWaves, const FAudioAnalysisSettings& InSettings)
			: Result(InResult)
			, Settings(InSettings)
			, bCanceled(MakeShared<std::atomic<bool>>(false))
			, MaxInFlight(FMath::Max(1, FTaskGraphInterface::Get().GetNumWorkerThreads()))
		{
			Algo::Transform(InWaves, Waves, [](USoundWave* Wave)
			{
				return TStrongObjectPtr<USoundWave>(Wave);
			});
			Reports.SetNum(Waves.Num());
		}

		/** Returns false once the job has completed its result and has no tasks left running. */
		bool Tick()
		{
			if (!bCanceled->load() && (Result->bIsComplete || Result->IsCanceled()))
			{
				Cancel(FString::Printf(TEXT("%s: canceled"), Private::AnalyzeSoundWavesName));
			}

			CollectFinishedTasks();

			if (bCanceled->load())
			{
				return !InFlight.IsEmpty();
			}

			const double Deadline = FPlatformTime::Seconds() + Private::ReadBudgetSeconds;
			while (NextToRead < Waves.Num() && InFlight.Num() < MaxInFlight)
			{
				Start(NextToRead++);
				if (FPlatformTime::Seconds() >= Deadline)
				{
					break;
				}
			}

			if (NextToRead == Waves.Num() && InFlight.IsEmpty())
			{
				Complete();
				return false;
			}
			return true;
		}

		/** Completes the result with Reason if it isn't already, and stops the analysis. Doesn't wait for running tasks. */
		void Cancel(const FString& Reason)
		{
			bCanceled->store(true);
			if (!Result->bIsComplete)
			{
				Result->SetError(Reason);
			}
		}

		void WaitForTasks()
		{
			for (FInFlight& Item : InFlight)
			{
				Item.Task.Wait();
			}
			InFlight.Reset();
		}

	private:
		struct FInFlight
		{
			int32 Index = INDEX_NONE;
			TSharedRef<FWaveAnalysis> Analysis;
			UE::Tasks::FTask Task;
		};

		void Start(int32 Index)
		{
			const USoundWave& Wave = *Waves[Index];
			TSharedRef<FWaveAnalysis> Analysis = MakeShared<FWaveAnalysis>();
			uint32 SampleRate = 0;
			if (!Wave.GetImportedSoundWaveData(Analysis->Pcm16, SampleRate, Analysis->ChannelOrder)
				|| SampleRate == 0
				|| Analysis->ChannelOrder.IsEmpty()
				|| Analysis->Pcm16.Num() < Analysis->ChannelOrder.Num() * static_cast<int32>(sizeof(int16))
				|| HasMissingChannels(Wave, Analysis->ChannelOrder))
			{
				UnreadableIndices.Add(Index);
				return;
			}
			Analysis->SampleRate = static_cast<float>(SampleRate);
			Analysis->Transformations = Waves[Index]->CreateTransformations();

			if (Settings.bAnalyzeOnsets)
			{
				TUniquePtr<IAnalyzerNRTSettings> DefaultOnsetSettings = GetDefault<UOnsetNRTSettings>()->GetSettings(Analysis->SampleRate, Analysis->ChannelOrder.Num());
				FOnsetNRTSettings& OnsetSettings = Analysis->OnsetSettings.Emplace(*static_cast<FOnsetNRTSettings*>(DefaultOnsetSettings.Get()));
				OnsetSettings.bDownmixToMono = true;
			}

			UE::Tasks::FTask Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Analysis, Settings = Settings, bCanceled = bCanceled]()
			{
				const int32 NumChannels = Analysis->ChannelOrder.Num();
				int32 NumSamples = Analysis->Pcm16.Num() / sizeof(int16);
				NumSamples -= NumSamples % NumChannels;

				FAlignedFloatBuffer Samples;
				Samples.SetNumUninitialized(NumSamples);
				ArrayPcm16ToFloat(MakeArrayView(reinterpret_cast<const int16*>(Analysis->Pcm16.GetData()), NumSamples), Samples);
				Analysis->Pcm16.Empty();

				if (!ApplyTransformations(*Analysis, Samples))
				{
					Analysis->bTransformationsChangeFormat = true;
					return;
				}
				Samples.SetNum(Samples.Num() - Samples.Num() % NumChannels, EAllowShrinking::No);

				const FOnsetNRTSettings* OnsetSettings = Analysis->OnsetSettings.GetPtrOrNull();
				Analysis->bAnalyzed = Analyze(Samples, Analysis->SampleRate, Analysis->ChannelOrder, Settings, OnsetSettings, *bCanceled, Analysis->Report);
			});
			InFlight.Add({ Index, MoveTemp(Analysis), MoveTemp(Task) });
		}

		void CollectFinishedTasks()
		{
			for (int32 ItemIndex = InFlight.Num() - 1; ItemIndex >= 0; --ItemIndex)
			{
				FInFlight& Item = InFlight[ItemIndex];
				if (!Item.Task.IsCompleted())
				{
					continue;
				}
				if (Item.Analysis->bAnalyzed)
				{
					Reports[Item.Index] = MoveTemp(Item.Analysis->Report);
					Reports[Item.Index].Sound = Waves[Item.Index].Get();
				}
				else if (Item.Analysis->bTransformationsChangeFormat)
				{
					FormatChangingIndices.Add(Item.Index);
				}
				InFlight.RemoveAtSwap(ItemIndex);
			}
		}

		void Complete()
		{
			using namespace UE::Audio::EditorScripting;

			if (UnreadableIndices.IsEmpty() && FormatChangingIndices.IsEmpty())
			{
				Result->SetValue(MoveTemp(Reports));
				return;
			}

			auto JoinNames = [this](TArray<int32>& Indices)
			{
				Indices.Sort();
				return FString::JoinBy(Indices, TEXT(", "), [this](int32 Index)
				{
					return FString::Printf(TEXT("'%s'"), *ToDisplayPath(Waves[Index].Get()));
				});
			};

			TArray<FString> Problems;
			if (!UnreadableIndices.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("couldn't read the imported audio of %s"), *JoinNames(UnreadableIndices)));
			}
			if (!FormatChangingIndices.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("the transformations of %s change the sample rate or channel count, which the cook doesn't support"), *JoinNames(FormatChangingIndices)));
			}
			Result->SetError(FString::Printf(TEXT("%s: %s"), Private::AnalyzeSoundWavesName, *FString::Join(Problems, TEXT("; "))));
		}

		TStrongObjectPtr<UAudioAnalysisReportsResult> Result;
		TArray<TStrongObjectPtr<USoundWave>> Waves;
		FAudioAnalysisSettings Settings;
		TSharedRef<std::atomic<bool>> bCanceled;
		int32 MaxInFlight = 1;
		int32 NextToRead = 0;
		TArray<FInFlight> InFlight;
		TArray<FAudioAnalysisReport> Reports;
		TArray<int32> UnreadableIndices;
		TArray<int32> FormatChangingIndices;
	};
}

UAudioAnalysisReportsResult* UAudioAnalysisSubsystem::AnalyzeSoundWaves(const TArray<USoundWave*>& Waves, const FAudioAnalysisSettings& Settings)
{
	using namespace Audio::AnalysisSubsystem;
	using namespace UE::Audio::EditorScripting;

	if (bIsShuttingDown)
	{
		RaiseError(Private::AnalyzeSoundWavesName, TEXT("the editor is shutting down"));
		return nullptr;
	}

	TArray<FString> Problems;

	const float BlockStepSeconds = Audio::FLKFSNRTSettings{}.AnalysisPeriod;
	if (Settings.bAnalyzeLoudnessCurve && !(FMath::IsFinite(Settings.LoudnessCurveIntervalSeconds) && Settings.LoudnessCurveIntervalSeconds >= BlockStepSeconds))
	{
		Problems.Add(FString::Printf(TEXT("LoudnessCurveIntervalSeconds must be finite and at least %g, not %g"), BlockStepSeconds, Settings.LoudnessCurveIntervalSeconds));
	}

	if (!(FMath::IsFinite(Settings.SilenceThresholdDb) && Settings.SilenceThresholdDb <= 0.f))
	{
		Problems.Add(FString::Printf(TEXT("SilenceThresholdDb must be a finite dBFS level of at most 0, not %g"), Settings.SilenceThresholdDb));
	}

	for (int32 Index = 0; Index < Waves.Num(); ++Index)
	{
		const USoundWave* Wave = Waves[Index];
		if (!Wave)
		{
			Problems.Add(FString::Printf(TEXT("Waves[%d] must not be None"), Index));
		}
		else if (!CanReadAsset(Wave))
		{
			Problems.Add(FString::Printf(TEXT("'%s' is not accessible"), *ToDisplayPath(Wave)));
		}
		else if (Wave->IsA<USoundWaveProcedural>() || Wave->IsProcedurallyGenerated())
		{
			Problems.Add(FString::Printf(TEXT("'%s' is procedural, so it has no imported audio"), *ToDisplayPath(Wave)));
		}
		else if (!Wave->RawData.HasPayloadData())
		{
			Problems.Add(FString::Printf(TEXT("'%s' has no imported audio"), *ToDisplayPath(Wave)));
		}
	}

	if (!Problems.IsEmpty())
	{
		RaiseError(Private::AnalyzeSoundWavesName, FString::Join(Problems, TEXT("; ")));
		return nullptr;
	}

	UAudioAnalysisReportsResult* Result = NewObject<UAudioAnalysisReportsResult>();
	if (Waves.IsEmpty())
	{
		Result->SetValue({});
		return Result;
	}

	Jobs.Add(MakeShared<FAnalyzeSoundWavesJob>(Result, Waves, Settings));
	if (!TickerHandle.IsValid())
	{
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UAudioAnalysisSubsystem::Tick));
	}
	return Result;
}

TArray<FSoundWaveBakedAnalysis> UAudioAnalysisSubsystem::GetSoundWaveBakedAnalysis(const TArray<USoundWave*>& Waves)
{
	using namespace Audio::AnalysisSubsystem;
	using namespace UE::Audio::EditorScripting;

	TArray<FString> Problems;
	for (int32 Index = 0; Index < Waves.Num(); ++Index)
	{
		const USoundWave* Wave = Waves[Index];
		if (!Wave)
		{
			Problems.Add(FString::Printf(TEXT("Waves[%d] must not be None"), Index));
		}
		else if (!CanReadAsset(Wave))
		{
			Problems.Add(FString::Printf(TEXT("'%s' is not accessible"), *ToDisplayPath(Wave)));
		}
		else
		{
			AddBakedAnalysisProblems(*Wave, Problems);
		}
	}

	if (!Problems.IsEmpty())
	{
		RaiseError(Private::GetSoundWaveBakedAnalysisName, FString::Join(Problems, TEXT("; ")));
		return {};
	}

	TArray<FSoundWaveBakedAnalysis> Analyses;
	Analyses.Reserve(Waves.Num());
	for (USoundWave* Wave : Waves)
	{
		Analyses.Add(MakeBakedAnalysis(*Wave));
	}
	return Analyses;
}

void UAudioAnalysisSubsystem::Deinitialize()
{
	using namespace Audio::AnalysisSubsystem;

	// Canceling completes results, whose listeners run inline; with new work refused, one pass empties the list. Tasks
	// run code from this module, so they have to finish before it can unload.
	bIsShuttingDown = true;
	const TArray<TSharedPtr<FAnalyzeSoundWavesJob>> Canceling = MoveTemp(Jobs);
	for (const TSharedPtr<FAnalyzeSoundWavesJob>& Job : Canceling)
	{
		Job->Cancel(FString::Printf(TEXT("%s: the editor shut down before analysis finished"), Private::AnalyzeSoundWavesName));
		Job->WaitForTasks();
	}

	FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
	TickerHandle.Reset();

	Super::Deinitialize();
}

bool UAudioAnalysisSubsystem::Tick(float DeltaTime)
{
	using Audio::AnalysisSubsystem::FAnalyzeSoundWavesJob;

	// Completing a result broadcasts OnCompleted inline, and a listener may start another analysis, so tick a list
	// AnalyzeSoundWaves can't add to, then keep whatever it added.
	TArray<TSharedPtr<FAnalyzeSoundWavesJob>> Ticking = MoveTemp(Jobs);
	Ticking.RemoveAll([](const TSharedPtr<FAnalyzeSoundWavesJob>& Job)
	{
		return !Job->Tick();
	});
	Ticking.Append(MoveTemp(Jobs));
	Jobs = MoveTemp(Ticking);

	if (Jobs.IsEmpty())
	{
		TickerHandle.Reset();
		return false;
	}
	return true;
}
