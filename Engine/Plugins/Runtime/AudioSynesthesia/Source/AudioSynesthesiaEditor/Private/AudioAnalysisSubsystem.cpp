// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioAnalysisSubsystem.h"

#include <atomic>

#include "Algo/Transform.h"
#include "Async/TaskGraphInterfaces.h"
#include "AudioAnalysisMeasurements.h"
#include "AudioEditorScriptingUtils.h"
#include "DSP/AudioChannelUtils.h"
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
		const TCHAR* const AnalyzeSoundWaveDifferenceName = TEXT("AnalyzeSoundWaveDifference");

		// Game-thread time a job may spend per tick reading imported audio, which can block on loading the payload.
		constexpr double ReadBudgetSeconds = 0.005;

		// Bounds the alignment search's time, which grows with the number of lags it tries.
		constexpr float MaxAlignmentSeconds = 1.f;

		const TCHAR* const RebakeHint = TEXT("setting any of its analysis properties with set_editor_property bakes it (with notify_mode ALWAYS if the value is unchanged)");
	}

	// The wave whose imported audio the bake reads.
	static const USoundWave& GetBakeSource(const USoundWave& Wave)
	{
		return Wave.OverrideSoundToUseForAnalysis ? *Wave.OverrideSoundToUseForAnalysis : Wave;
	}

	// Frames of imported audio the bake reads, all of it (the bake ignores transformations), or INDEX_NONE if it can't be
	// read, as when a virtualized payload can't be fetched.
	static int32 GetNumBakeSourceFrames(const USoundWave& Wave)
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
	static void AddBakedAnalysisProblems(const USoundWave& Wave, TArray<FString>& OutProblems)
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

	static FSoundWaveBakedAnalysis MakeBakedAnalysis(USoundWave& Wave)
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

	// Adds why Wave, named Label when it's None, can't be analyzed, before any work starts. Returns false if it added one.
	static bool AddWaveProblem(const USoundWave* Wave, const FString& Label, TArray<FString>& OutProblems)
	{
		using namespace UE::Audio::EditorScripting;

		if (!Wave)
		{
			OutProblems.Add(FString::Printf(TEXT("%s must not be None"), *Label));
		}
		else if (!CanReadAsset(Wave))
		{
			OutProblems.Add(FString::Printf(TEXT("'%s' is not accessible"), *ToDisplayPath(Wave)));
		}
		else if (Wave->IsA<USoundWaveProcedural>() || Wave->IsProcedurallyGenerated())
		{
			OutProblems.Add(FString::Printf(TEXT("'%s' is procedural, so it has no imported audio"), *ToDisplayPath(Wave)));
		}
		else if (!Wave->RawData.HasPayloadData())
		{
			OutProblems.Add(FString::Printf(TEXT("'%s' has no imported audio"), *ToDisplayPath(Wave)));
		}
		else
		{
			return true;
		}
		return false;
	}

	/** Work a script call started, ticked on the game thread until it completes its result. */
	class FAnalysisJob
	{
	public:
		virtual ~FAnalysisJob() = default;

		/** Returns false once the job has completed its result and has no tasks left running. */
		virtual bool Tick() = 0;

		/** Completes the result with Reason if it isn't already, and stops the work. Doesn't wait for running tasks. */
		virtual void Cancel(const FString& Reason) = 0;

		virtual void WaitForTasks() = 0;

		/** The script function that started the job, for its messages. */
		virtual const TCHAR* GetFunctionName() const = 0;
	};

	// A wave's imported audio and transformations, read on the game thread for a task to convert and transform.
	struct FWaveAudio
	{
		TArray<uint8> Pcm16;
		float SampleRate = 0.f;
		TArray<EAudioSpeakers> ChannelOrder;
		// As the mixer plays it: its four channels are AmbiX components in the quad slots, not speaker feeds.
		bool bIsFirstOrderAmbisonic = false;
		TArray<FTransformationPtr> Transformations;
	};

	// For more than two channels, GetImportedSoundWaveData interleaves at the wave's NumChannels stride but lists only the
	// channels that have data, so a channel missing from a damaged import would misalign every channel after it.
	static bool HasMissingChannels(const USoundWave& Wave, TConstArrayView<EAudioSpeakers> ChannelOrder)
	{
		return Wave.NumChannels > 2 && ChannelOrder.Num() != Wave.NumChannels;
	}

	// Returns false, with the reason in OutProblem, if Wave's imported audio can't be read or is damaged.
	static bool ReadWaveAudio(const USoundWave& Wave, FWaveAudio& OutAudio, FString& OutProblem)
	{
		uint32 SampleRate = 0;
		if (!Wave.GetImportedSoundWaveData(OutAudio.Pcm16, SampleRate, OutAudio.ChannelOrder))
		{
			// GetImportedSoundWaveData logs the specific reason on every failure.
			OutProblem = TEXT("its stored audio couldn't be parsed; LogAudio has the details");
			return false;
		}
		if (SampleRate == 0)
		{
			OutProblem = TEXT("its stored sample rate is 0");
			return false;
		}
		if (OutAudio.ChannelOrder.IsEmpty())
		{
			OutProblem = TEXT("its stored audio has no usable channels");
			return false;
		}
		if (OutAudio.Pcm16.Num() < OutAudio.ChannelOrder.Num() * static_cast<int32>(sizeof(int16)))
		{
			OutProblem = TEXT("its stored audio is shorter than one frame");
			return false;
		}
		if (HasMissingChannels(Wave, OutAudio.ChannelOrder))
		{
			OutProblem = FString::Printf(TEXT("only %d of its %d channels have data"), OutAudio.ChannelOrder.Num(), Wave.NumChannels);
			return false;
		}
		OutAudio.SampleRate = static_cast<float>(SampleRate);
		OutAudio.bIsFirstOrderAmbisonic = Wave.bIsAmbisonics && OutAudio.ChannelOrder.Num() == ChannelUtils::NumFirstOrderAmbisonicChannels;
		OutAudio.Transformations = Wave.CreateTransformations();
		return true;
	}

	// Returns false if the transformations change the sample rate or channel count, which the cook doesn't support.
	static bool ApplyTransformations(const FWaveAudio& Audio, FAlignedFloatBuffer& InOutSamples)
	{
		FWaveformTransformationWaveInfo TransformationInfo;
		TransformationInfo.Audio = &InOutSamples;
		TransformationInfo.NumChannels = Audio.ChannelOrder.Num();
		TransformationInfo.SampleRate = Audio.SampleRate;
		for (const FTransformationPtr& Transformation : Audio.Transformations)
		{
			if (Transformation)
			{
				Transformation->ProcessAudio(TransformationInfo);
			}
		}
		return TransformationInfo.NumChannels == Audio.ChannelOrder.Num() && TransformationInfo.SampleRate == Audio.SampleRate;
	}

	// Converts Audio's 16-bit PCM to float, freeing the PCM, and runs its transformations on it as the cook does before
	// encoding, so the measurement is of what cooks and plays. Returns false if the transformations change the sample
	// rate or channel count.
	static bool ConvertAndTransform(FWaveAudio& Audio, FAlignedFloatBuffer& OutSamples)
	{
		const int32 NumChannels = Audio.ChannelOrder.Num();
		int32 NumSamples = Audio.Pcm16.Num() / sizeof(int16);
		NumSamples -= NumSamples % NumChannels;

		OutSamples.SetNumUninitialized(NumSamples);
		ArrayPcm16ToFloat(MakeArrayView(reinterpret_cast<const int16*>(Audio.Pcm16.GetData()), NumSamples), OutSamples);
		Audio.Pcm16.Empty();

		if (!ApplyTransformations(Audio, OutSamples))
		{
			return false;
		}
		OutSamples.SetNum(OutSamples.Num() - OutSamples.Num() % NumChannels, EAllowShrinking::No);
		return true;
	}

	// One wave's audio and report, shared with the task that analyzes it.
	struct FWaveAnalysis
	{
		FWaveAudio Audio;
		TOptional<FOnsetNRTSettings> OnsetSettings;
		FAudioAnalysisReport Report;
		bool bAnalyzed = false;
		bool bTransformationsChangeFormat = false;
	};

	class FAnalyzeSoundWavesJob : public FAnalysisJob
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

		virtual bool Tick() override
		{
			if (!bCanceled->load() && (Result->bIsComplete || Result->IsCanceled()))
			{
				Cancel(FString::Printf(TEXT("%s: canceled"), GetFunctionName()));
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

		virtual void Cancel(const FString& Reason) override
		{
			bCanceled->store(true);
			if (!Result->bIsComplete)
			{
				Result->SetError(Reason);
			}
		}

		virtual void WaitForTasks() override
		{
			for (FInFlight& Item : InFlight)
			{
				Item.Task.Wait();
			}
			InFlight.Reset();
		}

		virtual const TCHAR* GetFunctionName() const override
		{
			return Private::AnalyzeSoundWavesName;
		}

	private:
		struct FInFlight
		{
			int32 Index = INDEX_NONE;
			TSharedRef<FWaveAnalysis> Analysis;
			UE::Tasks::FTask Task;
		};

		struct FUnreadableWave
		{
			int32 Index = INDEX_NONE;
			FString Problem;
		};

		void Start(int32 Index)
		{
			check(Waves.IsValidIndex(Index));

			TSharedRef<FWaveAnalysis> Analysis = MakeShared<FWaveAnalysis>();
			FString Problem;
			if (!ReadWaveAudio(*Waves[Index], Analysis->Audio, Problem))
			{
				UnreadableWaves.Add({ Index, MoveTemp(Problem) });
				return;
			}

			if (Settings.bAnalyzeOnsets)
			{
				TUniquePtr<IAnalyzerNRTSettings> DefaultOnsetSettings = GetDefault<UOnsetNRTSettings>()->GetSettings(Analysis->Audio.SampleRate, Analysis->Audio.ChannelOrder.Num());
				FOnsetNRTSettings& OnsetSettings = Analysis->OnsetSettings.Emplace(*static_cast<FOnsetNRTSettings*>(DefaultOnsetSettings.Get()));
				OnsetSettings.bDownmixToMono = true;
			}

			UE::Tasks::FTask Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Analysis, Settings = Settings, bCanceled = bCanceled]()
			{
				FAlignedFloatBuffer Samples;
				if (!ConvertAndTransform(Analysis->Audio, Samples))
				{
					Analysis->bTransformationsChangeFormat = true;
					return;
				}

				const FOnsetNRTSettings* OnsetSettings = Analysis->OnsetSettings.GetPtrOrNull();
				Analysis->bAnalyzed = Analyze(Samples, Analysis->Audio.SampleRate, Analysis->Audio.ChannelOrder, Analysis->Audio.bIsFirstOrderAmbisonic, Settings, OnsetSettings, *bCanceled, Analysis->Report);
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

			if (UnreadableWaves.IsEmpty() && FormatChangingIndices.IsEmpty())
			{
				Result->SetValue(MoveTemp(Reports));
				return;
			}

			TArray<FString> Problems;
			if (!UnreadableWaves.IsEmpty())
			{
				// Start reads the waves in order, so these are already sorted.
				const FString Unreadable = FString::JoinBy(UnreadableWaves, TEXT(", "), [this](const FUnreadableWave& Wave)
				{
					return FString::Printf(TEXT("'%s' (%s)"), *ToDisplayPath(Waves[Wave.Index].Get()), *Wave.Problem);
				});
				Problems.Add(FString::Printf(TEXT("couldn't read the imported audio of %s"), *Unreadable));
			}
			if (!FormatChangingIndices.IsEmpty())
			{
				FormatChangingIndices.Sort();
				const FString FormatChanging = FString::JoinBy(FormatChangingIndices, TEXT(", "), [this](int32 Index)
				{
					return FString::Printf(TEXT("'%s'"), *ToDisplayPath(Waves[Index].Get()));
				});
				Problems.Add(FString::Printf(TEXT("the transformations of %s change the sample rate or channel count, which the cook doesn't support"), *FormatChanging));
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
		TArray<FUnreadableWave> UnreadableWaves;
		TArray<int32> FormatChangingIndices;
	};

	class FAnalyzeSoundWaveDifferenceJob : public FAnalysisJob
	{
	public:
		FAnalyzeSoundWaveDifferenceJob(UAudioDifferenceResult* InResult, USoundWave* InReference, USoundWave* InOther, const FAudioDifferenceSettings& InSettings)
			: Result(InResult)
			, Reference(InReference)
			, Other(InOther)
			, Settings(InSettings)
			, bCanceled(MakeShared<std::atomic<bool>>(false))
		{
		}

		virtual bool Tick() override
		{
			if (!bCanceled->load() && (Result->bIsComplete || Result->IsCanceled()))
			{
				Cancel(FString::Printf(TEXT("%s: canceled"), GetFunctionName()));
			}

			if (bCanceled->load())
			{
				return Task.IsValid() && !Task.IsCompleted();
			}
			if (!Task.IsValid())
			{
				return Start();
			}
			if (!Task.IsCompleted())
			{
				return true;
			}
			Complete();
			return false;
		}

		virtual void Cancel(const FString& Reason) override
		{
			bCanceled->store(true);
			if (!Result->bIsComplete)
			{
				Result->SetError(Reason);
			}
		}

		virtual void WaitForTasks() override
		{
			if (Task.IsValid())
			{
				Task.Wait();
			}
		}

		virtual const TCHAR* GetFunctionName() const override
		{
			return Private::AnalyzeSoundWaveDifferenceName;
		}

	private:
		// Both waves' audio and the report, shared with the task that compares them.
		struct FComparison
		{
			FWaveAudio ReferenceAudio;
			FWaveAudio OtherAudio;
			FAudioDifferenceReport Report;
			bool bAnalyzed = false;
			bool bReferenceChangesFormat = false;
			bool bOtherChangesFormat = false;
		};

		// Reads one wave per call, since a read can block on loading its payload, then starts comparing them. Returns false
		// if it completed the result instead.
		bool Start()
		{
			using namespace UE::Audio::EditorScripting;

			if (!Comparison.IsValid())
			{
				Comparison = MakeShared<FComparison>();
				bReferenceIsReadable = ReadWaveAudio(*Reference, Comparison->ReferenceAudio, ReferenceProblem);
				return true;
			}

			TSharedRef<FComparison> NewComparison = Comparison.ToSharedRef();
			TArray<FString> Unreadable;
			if (!bReferenceIsReadable)
			{
				Unreadable.AddUnique(FString::Printf(TEXT("'%s' (%s)"), *ToDisplayPath(Reference.Get()), *ReferenceProblem));
			}
			FString OtherProblem;
			if (!ReadWaveAudio(*Other, NewComparison->OtherAudio, OtherProblem))
			{
				Unreadable.AddUnique(FString::Printf(TEXT("'%s' (%s)"), *ToDisplayPath(Other.Get()), *OtherProblem));
			}
			if (!Unreadable.IsEmpty())
			{
				Result->SetError(FString::Printf(TEXT("%s: couldn't read the imported audio of %s"), GetFunctionName(), *FString::Join(Unreadable, TEXT(", "))));
				return false;
			}

			// The sounds' own settings were checked before the call returned, but the imported audio is what's compared.
			if (NewComparison->ReferenceAudio.SampleRate != NewComparison->OtherAudio.SampleRate)
			{
				Result->SetError(FString::Printf(TEXT("%s: the imported audio of '%s' and '%s' has different sample rates (%g and %g Hz)"),
					GetFunctionName(), *ToDisplayPath(Reference.Get()), *ToDisplayPath(Other.Get()), NewComparison->ReferenceAudio.SampleRate, NewComparison->OtherAudio.SampleRate));
				return false;
			}
			if (NewComparison->ReferenceAudio.ChannelOrder != NewComparison->OtherAudio.ChannelOrder
				|| NewComparison->ReferenceAudio.bIsFirstOrderAmbisonic != NewComparison->OtherAudio.bIsFirstOrderAmbisonic)
			{
				Result->SetError(FString::Printf(TEXT("%s: '%s' and '%s' have different speaker layouts"), GetFunctionName(), *ToDisplayPath(Reference.Get()), *ToDisplayPath(Other.Get())));
				return false;
			}

			Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [NewComparison, Settings = Settings, bCanceled = bCanceled]()
			{
				FAlignedFloatBuffer ReferenceSamples;
				FAlignedFloatBuffer OtherSamples;
				NewComparison->bReferenceChangesFormat = !ConvertAndTransform(NewComparison->ReferenceAudio, ReferenceSamples);
				NewComparison->bOtherChangesFormat = !ConvertAndTransform(NewComparison->OtherAudio, OtherSamples);
				if (NewComparison->bReferenceChangesFormat || NewComparison->bOtherChangesFormat)
				{
					return;
				}
				NewComparison->bAnalyzed = AnalyzeDifference(
					ReferenceSamples,
					OtherSamples,
					NewComparison->ReferenceAudio.SampleRate,
					NewComparison->ReferenceAudio.ChannelOrder,
					NewComparison->ReferenceAudio.bIsFirstOrderAmbisonic,
					Settings,
					*bCanceled,
					NewComparison->Report);
			});
			return true;
		}

		void Complete()
		{
			using namespace UE::Audio::EditorScripting;

			if (Comparison->bAnalyzed)
			{
				Comparison->Report.Reference = Reference.Get();
				Comparison->Report.Other = Other.Get();
				Result->SetValue(MoveTemp(Comparison->Report));
				return;
			}

			TArray<FString> FormatChanging;
			if (Comparison->bReferenceChangesFormat)
			{
				FormatChanging.AddUnique(FString::Printf(TEXT("'%s'"), *ToDisplayPath(Reference.Get())));
			}
			if (Comparison->bOtherChangesFormat)
			{
				FormatChanging.AddUnique(FString::Printf(TEXT("'%s'"), *ToDisplayPath(Other.Get())));
			}
			Result->SetError(FString::Printf(TEXT("%s: the transformations of %s change the sample rate or channel count, which the cook doesn't support"),
				GetFunctionName(), *FString::Join(FormatChanging, TEXT(", "))));
		}

		TStrongObjectPtr<UAudioDifferenceResult> Result;
		TStrongObjectPtr<USoundWave> Reference;
		TStrongObjectPtr<USoundWave> Other;
		FAudioDifferenceSettings Settings;
		TSharedRef<std::atomic<bool>> bCanceled;
		TSharedPtr<FComparison> Comparison;
		bool bReferenceIsReadable = false;
		FString ReferenceProblem;
		UE::Tasks::FTask Task;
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
		AddWaveProblem(Waves[Index], FString::Printf(TEXT("Waves[%d]"), Index), Problems);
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

	AddJob(MakeShared<FAnalyzeSoundWavesJob>(Result, Waves, Settings));
	return Result;
}

UAudioDifferenceResult* UAudioAnalysisSubsystem::AnalyzeSoundWaveDifference(USoundWave* Reference, USoundWave* Other, const FAudioDifferenceSettings& Settings)
{
	using namespace Audio::AnalysisSubsystem;
	using namespace UE::Audio::EditorScripting;

	if (bIsShuttingDown)
	{
		RaiseError(Private::AnalyzeSoundWaveDifferenceName, TEXT("the editor is shutting down"));
		return nullptr;
	}

	TArray<FString> Problems;

	if (!FMath::IsFinite(Settings.ThresholdDb))
	{
		Problems.Add(FString::Printf(TEXT("ThresholdDb must be finite, not %g"), Settings.ThresholdDb));
	}

	if (Settings.bAlign && !(FMath::IsFinite(Settings.MaxAlignmentSeconds) && Settings.MaxAlignmentSeconds > 0.f && Settings.MaxAlignmentSeconds <= Private::MaxAlignmentSeconds))
	{
		Problems.Add(FString::Printf(TEXT("MaxAlignmentSeconds must be more than 0 and at most %g, not %g"), Private::MaxAlignmentSeconds, Settings.MaxAlignmentSeconds));
	}

	const bool bReferenceIsUsable = AddWaveProblem(Reference, TEXT("Reference"), Problems);
	const bool bOtherIsUsable = AddWaveProblem(Other, TEXT("Other"), Problems);
	if (bReferenceIsUsable && bOtherIsUsable)
	{
		if (Reference->NumChannels != Other->NumChannels)
		{
			Problems.Add(FString::Printf(TEXT("'%s' and '%s' have different channel counts (%d and %d)"), *ToDisplayPath(Reference), *ToDisplayPath(Other), Reference->NumChannels, Other->NumChannels));
		}

		const uint32 ReferenceSampleRate = Reference->GetImportedSampleRate();
		const uint32 OtherSampleRate = Other->GetImportedSampleRate();
		if (ReferenceSampleRate != 0 && OtherSampleRate != 0 && ReferenceSampleRate != OtherSampleRate)
		{
			Problems.Add(FString::Printf(TEXT("'%s' and '%s' have different sample rates (%u and %u Hz)"), *ToDisplayPath(Reference), *ToDisplayPath(Other), ReferenceSampleRate, OtherSampleRate));
		}
	}

	if (!Problems.IsEmpty())
	{
		RaiseError(Private::AnalyzeSoundWaveDifferenceName, FString::Join(Problems, TEXT("; ")));
		return nullptr;
	}

	UAudioDifferenceResult* Result = NewObject<UAudioDifferenceResult>();
	AddJob(MakeShared<FAnalyzeSoundWaveDifferenceJob>(Result, Reference, Other, Settings));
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
	const TArray<TSharedPtr<FAnalysisJob>> Canceling = MoveTemp(Jobs);
	for (const TSharedPtr<FAnalysisJob>& Job : Canceling)
	{
		Job->Cancel(FString::Printf(TEXT("%s: the editor shut down before analysis finished"), Job->GetFunctionName()));
		Job->WaitForTasks();
	}

	FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
	TickerHandle.Reset();

	Super::Deinitialize();
}

void UAudioAnalysisSubsystem::AddJob(TSharedPtr<Audio::AnalysisSubsystem::FAnalysisJob>&& Job)
{
	Jobs.Add(MoveTemp(Job));
	if (!TickerHandle.IsValid())
	{
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UAudioAnalysisSubsystem::Tick));
	}
}

bool UAudioAnalysisSubsystem::Tick(float DeltaTime)
{
	using Audio::AnalysisSubsystem::FAnalysisJob;

	// Completing a result broadcasts OnCompleted inline, and a listener may start another analysis, so tick a list
	// AddJob can't add to, then keep whatever it added.
	TArray<TSharedPtr<FAnalysisJob>> Ticking = MoveTemp(Jobs);
	Ticking.RemoveAll([](const TSharedPtr<FAnalysisJob>& Job)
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
