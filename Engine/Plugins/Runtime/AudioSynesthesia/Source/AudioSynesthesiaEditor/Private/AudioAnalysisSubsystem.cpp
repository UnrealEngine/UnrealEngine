// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioAnalysisSubsystem.h"

#include <atomic>

#include "Algo/Count.h"
#include "Algo/Sort.h"
#include "Algo/Transform.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Async/TaskGraphInterfaces.h"
#include "Audio/AudioSpeakers.h"
#include "AudioAnalysisMeasurements.h"
#include "AudioDeviceManager.h"
#include "AudioEditorScriptingUtils.h"
#include "AudioSoundRenderer.h"
#include "AudioThread.h"
#include "CoreGlobals.h"
#include "DSP/AudioChannelUtils.h"
#include "DSP/FloatArrayMath.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IAssetTools.h"
#include "IWaveformTransformation.h"
#include "LKFSNRTFactory.h"
#include "Misc/PackageName.h"
#include "OnsetNRT.h"
#include "OnsetNRTFactory.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "Tasks/Task.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioAnalysisSubsystem)

namespace Audio::AnalysisSubsystem
{
	namespace Private
	{
		const TCHAR* const AnalyzeSoundWavesName = TEXT("AnalyzeSoundWaves");
		const TCHAR* const AnalyzeSoundWaveDifferenceName = TEXT("AnalyzeSoundWaveDifference");

		// Game-thread time a job may spend per tick reading imported audio, which can block on loading the payload.
		constexpr double ReadBudgetSeconds = 0.005;

		// Bounds the alignment search's time, which grows with the number of lags it tries.
		constexpr float MaxAlignmentSeconds = 1.f;
	}

	// Adds why Wave, named Label when it's None, can't be analyzed, before any work starts. Returns false if it added one.
	// NoImportedAudioHint follows the problem for a wave with no imported audio.
	static bool AddWaveProblem(const USoundWave* Wave, const FString& Label, TArray<FString>& OutProblems, const TCHAR* NoImportedAudioHint = TEXT(""))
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
			OutProblems.Add(FString::Printf(TEXT("'%s' is procedural, so it has no imported audio%s"), *ToDisplayPath(Wave), NoImportedAudioHint));
		}
		else if (!Wave->RawData.HasPayloadData())
		{
			OutProblems.Add(FString::Printf(TEXT("'%s' has no imported audio%s"), *ToDisplayPath(Wave), NoImportedAudioHint));
		}
		else
		{
			return true;
		}
		return false;
	}

	static void AddAnalysisSettingsProblems(const FAudioAnalysisSettings& Settings, TArray<FString>& OutProblems)
	{
		const float BlockStepSeconds = Audio::FLKFSNRTSettings{}.AnalysisPeriod;
		if (Settings.bAnalyzeLoudnessCurve && !(FMath::IsFinite(Settings.LoudnessCurveIntervalSeconds) && Settings.LoudnessCurveIntervalSeconds >= BlockStepSeconds))
		{
			OutProblems.Add(FString::Printf(TEXT("LoudnessCurveIntervalSeconds must be finite and at least %g, not %g"), BlockStepSeconds, Settings.LoudnessCurveIntervalSeconds));
		}

		if (!(FMath::IsFinite(Settings.SilenceThresholdDb) && Settings.SilenceThresholdDb <= 0.f))
		{
			OutProblems.Add(FString::Printf(TEXT("SilenceThresholdDb must be a finite dBFS level of at most 0, not %g"), Settings.SilenceThresholdDb));
		}
	}

	// The onset detector's settings for audio of this format, unset unless Settings asks for onsets. Reads the project's
	// defaults, so call it on the game thread.
	static TOptional<FOnsetNRTSettings> MakeOnsetSettings(const FAudioAnalysisSettings& Settings, float SampleRate, int32 NumChannels)
	{
		TOptional<FOnsetNRTSettings> OnsetSettings;
		if (Settings.bAnalyzeOnsets)
		{
			TUniquePtr<IAnalyzerNRTSettings> DefaultOnsetSettings = GetDefault<UOnsetNRTSettings>()->GetSettings(SampleRate, NumChannels);
			OnsetSettings.Emplace(*static_cast<FOnsetNRTSettings*>(DefaultOnsetSettings.Get()));
			OnsetSettings->bDownmixToMono = true;
		}
		return OnsetSettings;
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

			Analysis->OnsetSettings = MakeOnsetSettings(Settings, Analysis->Audio.SampleRate, Analysis->Audio.ChannelOrder.Num());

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

	namespace Private
	{
		const TCHAR* const RenderSoundsName = TEXT("RenderSounds");
		const TCHAR* const AnalyzeRenderedSoundsName = TEXT("AnalyzeRenderedSounds");

		static float RenderBudgetMs = 8.f;
		static FAutoConsoleVariableRef CVarRenderBudgetMs(
			TEXT("au.AudioAnalysis.RenderBudgetMs"),
			RenderBudgetMs,
			TEXT("Game-thread time, in milliseconds, that UAudioAnalysisSubsystem's offline renders may take per editor tick, shared by all of them. Each render still runs at least one block per tick."),
			ECVF_Default);

		// Device behaviours a render relies on, each behind a killswitch.
		const TCHAR* const RenderKillswitches[] = {
			TEXT("au.nrt.AllowRenderOnRequestOnly"),
			TEXT("au.Deterministic.DeltaFromRenderedTime"),
			TEXT("au.AllowDevicesNotUpdatedByManager"),
			TEXT("au.Deterministic.SyncDecode"),
			TEXT("au.Deterministic.BlockForChunkLoads"),
			TEXT("au.Deterministic.SyncMetaSoundBuild"),
			TEXT("au.Deterministic.ExemptFromDeviceSwitchMuting"),
			TEXT("au.NonRealtime.IgnoreAppVolume"),
		};

		static bool IsKillswitchOff(const TCHAR* Killswitch)
		{
			const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Killswitch);
			return CVar && !CVar->GetBool();
		}

		// When this editor tick's renders have to stop, shared by every render job.
		static double GetRenderDeadline()
		{
			static uint64 DeadlineFrame = MAX_uint64;
			static double Deadline = 0.0;
			if (DeadlineFrame != GFrameCounter)
			{
				DeadlineFrame = GFrameCounter;
				Deadline = FPlatformTime::Seconds() + FMath::Max(0.f, RenderBudgetMs) / 1000.0;
			}
			return Deadline;
		}
	}

	// True if Sound can be played but not edited under the current folder permissions.
	static bool IsReadOnly(const USoundBase& Sound)
	{
		if (Sound.GetOutermost() == GetTransientPackage() || Sound.HasAnyFlags(RF_Transient))
		{
			return false;
		}
		return FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get().IsAssetReadOnly(FAssetData(&Sound));
	}

	static void AddParameterProblems(const USoundBase& Sound, const FAudioRenderSettings& Settings, TArray<FString>& OutProblems)
	{
		using namespace UE::Audio::EditorScripting;

		auto AddIfInvalid = [&Sound, &OutProblems](const FAudioParameter& Parameter, const FString& Label)
		{
			if (!Sound.IsParameterValid(Parameter))
			{
				OutProblems.Add(FString::Printf(TEXT("%s ('%s') isn't a valid parameter for '%s': it needs a name and a type, and a MetaSound must declare it as an input of that type"), *Label, *Parameter.ParamName.ToString(), *ToDisplayPath(&Sound)));
			}
		};

		for (int32 Index = 0; Index < Settings.Parameters.Num(); ++Index)
		{
			AddIfInvalid(Settings.Parameters[Index], FString::Printf(TEXT("Parameters[%d]"), Index));
		}
		for (int32 Index = 0; Index < Settings.ParameterEvents.Num(); ++Index)
		{
			AddIfInvalid(Settings.ParameterEvents[Index].Parameter, FString::Printf(TEXT("ParameterEvents[%d].Parameter"), Index));
		}
	}

	static bool IsRenderLengthValid(float Seconds)
	{
		return FMath::IsFinite(Seconds) && Seconds >= 0.f && Seconds <= FAudioRenderSettings::MaxRenderSeconds;
	}

	// Adds why renders with Settings can't run in this process, or with these settings, before any work starts.
	static void AddRenderSettingsProblems(const FAudioRenderSettings& Settings, TArray<FString>& OutProblems)
	{
		if (!FAudioDeviceManager::Get())
		{
			OutProblems.Add(TEXT("audio is disabled in this process (-nosound)"));
		}
		else if (FAudioThread::IsUsingThreadedAudio())
		{
			// The render pumps its device on the game thread, which only works when no audio thread owns the device's state.
			OutProblems.Add(TEXT("this process runs an audio thread, and offline renders need audio to run on the game thread, as the editor runs it"));
		}

		for (const TCHAR* Killswitch : Private::RenderKillswitches)
		{
			if (Private::IsKillswitchOff(Killswitch))
			{
				OutProblems.Add(FString::Printf(TEXT("offline renders need %s=1"), Killswitch));
			}
		}

		constexpr float MaxSeconds = FAudioRenderSettings::MaxRenderSeconds;
		const bool bDurationIsValid = IsRenderLengthValid(Settings.DurationSeconds);
		if (!bDurationIsValid)
		{
			OutProblems.Add(FString::Printf(TEXT("DurationSeconds must be finite, at least 0 and at most %g, not %g"), MaxSeconds, Settings.DurationSeconds));
		}
		const bool bTailIsValid = IsRenderLengthValid(Settings.TailSeconds);
		if (!bTailIsValid)
		{
			OutProblems.Add(FString::Printf(TEXT("TailSeconds must be finite, at least 0 and at most %g, not %g"), MaxSeconds, Settings.TailSeconds));
		}
		if (bDurationIsValid && bTailIsValid && Settings.DurationSeconds + Settings.TailSeconds > MaxSeconds)
		{
			OutProblems.Add(FString::Printf(TEXT("DurationSeconds plus TailSeconds must be at most %g, not %g"), MaxSeconds, Settings.DurationSeconds + Settings.TailSeconds));
		}

		if (Settings.bSpatialize && !Settings.SourceTransform.IsValid())
		{
			OutProblems.Add(TEXT("SourceTransform must be finite, with a normalized rotation"));
		}

		for (int32 Index = 0; Index < Settings.ParameterEvents.Num(); ++Index)
		{
			const float Time = Settings.ParameterEvents[Index].TimeSeconds;
			if (!(FMath::IsFinite(Time) && Time >= 0.f))
			{
				OutProblems.Add(FString::Printf(TEXT("ParameterEvents[%d].TimeSeconds must be finite and at least 0, not %g"), Index, Time));
			}
			else if (bDurationIsValid && Settings.DurationSeconds > 0.f && Time >= Settings.DurationSeconds)
			{
				OutProblems.Add(FString::Printf(TEXT("ParameterEvents[%d].TimeSeconds must be less than DurationSeconds (%g), not %g"), Index, Settings.DurationSeconds, Time));
			}
			else if (Time >= MaxSeconds)
			{
				OutProblems.Add(FString::Printf(TEXT("ParameterEvents[%d].TimeSeconds must be less than MaxRenderSeconds (%g), not %g"), Index, MaxSeconds, Time));
			}
		}
	}

	// What a render becomes, which decides whether a read-only sound may be rendered.
	enum class ERenderOutput : uint8
	{
		// Transient waves or a measurement, which leave nothing a user could edit.
		Transient,
		// New assets, which would give an editable copy of a sound the user can't edit.
		Assets,
	};

	// Adds why each of Sounds can't be rendered with Settings, before any work starts.
	static void AddRenderSoundProblems(TConstArrayView<USoundBase*> Sounds, const FAudioRenderSettings& Settings, ERenderOutput Output, TArray<FString>& OutProblems)
	{
		using namespace UE::Audio::EditorScripting;

		constexpr float MaxSeconds = FAudioRenderSettings::MaxRenderSeconds;
		const bool bLengthsAreValid = IsRenderLengthValid(Settings.DurationSeconds) && IsRenderLengthValid(Settings.TailSeconds);
		for (int32 Index = 0; Index < Sounds.Num(); ++Index)
		{
			const USoundBase* Sound = Sounds[Index];
			if (!Sound)
			{
				OutProblems.Add(FString::Printf(TEXT("Sounds[%d] must not be None"), Index));
				continue;
			}
			if (!CanReadAsset(Sound))
			{
				OutProblems.Add(FString::Printf(TEXT("'%s' is not accessible"), *ToDisplayPath(Sound)));
				continue;
			}

			if (bLengthsAreValid && Settings.DurationSeconds == 0.f)
			{
				// A one-shot MetaSound reports a length just under the looping one, since it isn't known until it plays.
				const float SoundSeconds = Sound->GetDuration();
				if (Sound->IsLooping())
				{
					OutProblems.Add(FString::Printf(TEXT("'%s' loops, so DurationSeconds must be more than 0"), *ToDisplayPath(Sound)));
				}
				else if (SoundSeconds < INDEFINITELY_LOOPING_DURATION - 1.f && SoundSeconds + Settings.TailSeconds > MaxSeconds)
				{
					OutProblems.Add(FString::Printf(TEXT("'%s' plays for %g s, so with TailSeconds it would render more than %g s; set DurationSeconds to render part of it"), *ToDisplayPath(Sound), SoundSeconds, MaxSeconds));
				}
			}

			AddParameterProblems(*Sound, Settings, OutProblems);

			if (Output == ERenderOutput::Assets && IsReadOnly(*Sound))
			{
				OutProblems.Add(FString::Printf(TEXT("'%s' is read-only, so it can be rendered only without a DestinationFolder"), *ToDisplayPath(Sound)));
			}
		}
	}

	/**
	 * Renders sounds one after another on the game thread, each on its own device, within the editor tick's render budget,
	 * and hands each finished render to the subclass.
	 */
	class FSoundRenderJob : public FAnalysisJob
	{
	public:
		FSoundRenderJob(UAsyncFunctionResult* InResult, const TArray<USoundBase*>& InSounds, const FAudioRenderSettings& InSettings)
			: Result(InResult)
			, Settings(InSettings)
		{
			Algo::Transform(InSounds, Sounds, [](USoundBase* Sound)
			{
				return TStrongObjectPtr<USoundBase>(Sound);
			});
			AddParameterObjects(Settings, ParameterObjects);
		}

		virtual bool Tick() override
		{
			if (!bCanceled && (Result->bIsComplete || Result->IsCanceled()))
			{
				Cancel(FString::Printf(TEXT("%s: canceled"), GetFunctionName()));
			}
			// The call checks these before it starts, but a hotfix can switch one off while the render runs. Once every sound
			// has rendered, only measurements that don't use them are left.
			const bool bIsRendering = Current.IsValid() || NextSound < Sounds.Num();
			for (const TCHAR* Killswitch : Private::RenderKillswitches)
			{
				if (!bCanceled && bIsRendering && Private::IsKillswitchOff(Killswitch))
				{
					Cancel(FString::Printf(TEXT("%s: %s was set to 0 during the render, and offline renders need it at 1"), GetFunctionName(), Killswitch));
				}
			}
			CollectFinishedTasks();
			if (bCanceled)
			{
				return HasRunningTasks();
			}

			const double Deadline = Private::GetRenderDeadline();
			do
			{
				if (!Current.IsValid())
				{
					if (NextSound == Sounds.Num())
					{
						if (HasRunningTasks())
						{
							return true;
						}
						Complete();
						return false;
					}
					if (!CanStartRender())
					{
						return true;
					}
					Current = MakeUnique<FSoundRender>(*Sounds[NextSound], Settings);
				}

				if (Current->Render(Deadline) == FSoundRender::EState::Rendering)
				{
					return true;
				}
				FinishCurrent();
			}
			while (FPlatformTime::Seconds() < Deadline);
			return true;
		}

		virtual void Cancel(const FString& Reason) override
		{
			bCanceled = true;
			Current.Reset();
			OnCanceled();
			if (!Result->bIsComplete)
			{
				Result->SetError(Reason + DescribeKeptWaves());
			}
		}

	protected:
		struct FFailure
		{
			int32 Index = INDEX_NONE;
			FString Problem;
		};

		/** Takes the finished render of Sounds[Index], adding to Failures if it can't use it. */
		virtual void OnRendered(int32 Index, FSoundRender& Render) = 0;

		/** Completes the result, once every sound has rendered and no task is running. */
		virtual void Complete() = 0;

		/** Takes the results of work the job started on other threads that has finished. Called once per tick. */
		virtual void CollectFinishedTasks()
		{
		}

		/** True while work the job started on other threads is still running, as of the last CollectFinishedTasks. */
		virtual bool HasRunningTasks() const
		{
			return false;
		}

		/** False to hold the next render back until running tasks finish. */
		virtual bool CanStartRender() const
		{
			return true;
		}

		virtual void OnCanceled()
		{
		}

		/** Names the assets already created, which stay when the call fails, for the end of its error. */
		virtual FString DescribeKeptWaves() const
		{
			return FString();
		}

		/** Each failure as the sound's path and its problem. */
		FString DescribeFailures() const
		{
			using namespace UE::Audio::EditorScripting;

			// Work on other threads can finish out of order.
			TArray<FFailure> Sorted = Failures;
			Algo::SortBy(Sorted, &FFailure::Index);
			return FString::JoinBy(Sorted, TEXT("; "), [this](const FFailure& Failure)
			{
				return FString::Printf(TEXT("'%s' %s"), *ToDisplayPath(Sounds[Failure.Index].Get()), *Failure.Problem);
			});
		}

		TStrongObjectPtr<UAsyncFunctionResult> Result;
		TArray<TStrongObjectPtr<USoundBase>> Sounds;
		FAudioRenderSettings Settings;
		TArray<FFailure> Failures;

	private:
		void FinishCurrent()
		{
			const int32 Index = NextSound++;
			TUniquePtr<FSoundRender> Render = MoveTemp(Current);
			if (Render->GetState() == FSoundRender::EState::Failed)
			{
				Failures.Add({ Index, Render->GetProblem() });
				return;
			}
			OnRendered(Index, *Render);
		}

		// The objects Settings' parameters refer to, which nothing the collector sees would otherwise keep.
		TArray<TStrongObjectPtr<UObject>> ParameterObjects;
		TUniquePtr<FSoundRender> Current;
		int32 NextSound = 0;
		bool bCanceled = false;
	};

	class FRenderSoundsJob : public FSoundRenderJob
	{
	public:
		FRenderSoundsJob(UAudioRenderResult* InResult, const TArray<USoundBase*>& InSounds, const FAudioRenderSettings& InSettings, const FString& InPackagePath)
			: FSoundRenderJob(InResult, InSounds, InSettings)
			, RenderResult(InResult)
			, PackagePath(InPackagePath)
		{
			Waves.SetNum(Sounds.Num());
		}

		virtual void WaitForTasks() override
		{
			// Renders run on the game thread, in Tick.
		}

		virtual const TCHAR* GetFunctionName() const override
		{
			return Private::RenderSoundsName;
		}

	protected:
		virtual void OnRendered(int32 Index, FSoundRender& Render) override
		{
			const Audio::FAlignedFloatBuffer Samples = Render.TakeSamples();
			FString Problem;
			USoundWave* Wave = CreateWave(*Sounds[Index], Samples, Render.GetNumChannels(), Render.GetSampleRate(), Problem);
			if (!Wave)
			{
				Failures.Add({ Index, MoveTemp(Problem) });
				return;
			}
			Waves[Index].Reset(Wave);
		}

		virtual void Complete() override
		{
			if (Failures.IsEmpty())
			{
				TArray<TObjectPtr<USoundWave>> Value;
				Algo::Transform(Waves, Value, [](const TStrongObjectPtr<USoundWave>& Wave) { return TObjectPtr<USoundWave>(Wave.Get()); });
				RenderResult->SetValue(MoveTemp(Value));
				return;
			}
			Result->SetError(FString::Printf(TEXT("%s: %s%s"), GetFunctionName(), *DescribeFailures(), *DescribeKeptWaves()));
		}

		// Empty for transient waves.
		virtual FString DescribeKeptWaves() const override
		{
			using namespace UE::Audio::EditorScripting;

			TArray<FString> Kept;
			if (!PackagePath.IsEmpty())
			{
				for (const TStrongObjectPtr<USoundWave>& Wave : Waves)
				{
					if (Wave.IsValid())
					{
						Kept.Add(FString::Printf(TEXT("'%s'"), *ToDisplayPath(Wave.Get())));
					}
				}
			}
			return Kept.IsEmpty() ? FString() : FString::Printf(TEXT("; the waves already rendered were kept: %s"), *FString::Join(Kept, TEXT(", ")));
		}

	private:
		USoundWave* CreateWave(const USoundBase& Sound, TConstArrayView<float> Samples, int32 NumChannels, int32 SampleRate, FString& OutProblem)
		{
			const FString Name = MakeRenderName(Sound);
			if (PackagePath.IsEmpty())
			{
				// Numbered as an asset would be; MakeUniqueObjectName would renumber a name that already ends in one.
				UPackage* Transient = GetTransientPackage();
				FString ObjectName = Name;
				for (int32 Suffix = 2; StaticFindObjectFast(nullptr, Transient, FName(*ObjectName)); ++Suffix)
				{
					ObjectName = FString::Printf(TEXT("%s_%d"), *Name, Suffix);
				}
				return CreateSoundWave(*Transient, FName(*ObjectName), RF_Transient, Samples, NumChannels, SampleRate, OutProblem);
			}

			const FString BasePackageName = PackagePath / Name;
			FString PackageName = BasePackageName;
			for (int32 Suffix = 2; FindPackage(nullptr, *PackageName) || FPackageName::DoesPackageExist(PackageName); ++Suffix)
			{
				PackageName = FString::Printf(TEXT("%s_%d"), *BasePackageName, Suffix);
			}

			UPackage* Package = CreatePackage(*PackageName);
			USoundWave* Wave = CreateSoundWave(*Package, FName(*FPackageName::GetLongPackageAssetName(PackageName)), RF_Public | RF_Standalone | RF_Transactional, Samples, NumChannels, SampleRate, OutProblem);
			if (Wave)
			{
				FAssetRegistryModule::AssetCreated(Wave);
				Wave->MarkPackageDirty();
			}
			return Wave;
		}

		// Kept alive by Result.
		UAudioRenderResult* RenderResult = nullptr;
		// Internal package path for new assets, or empty for transient waves.
		FString PackagePath;
		TArray<TStrongObjectPtr<USoundWave>> Waves;
	};

	class FAnalyzeRenderedSoundsJob : public FSoundRenderJob
	{
	public:
		FAnalyzeRenderedSoundsJob(UAudioAnalysisReportsResult* InResult, const TArray<USoundBase*>& InSounds, const FAudioRenderSettings& InRenderSettings, const FAudioAnalysisSettings& InAnalysisSettings)
			: FSoundRenderJob(InResult, InSounds, InRenderSettings)
			, ReportsResult(InResult)
			, AnalysisSettings(InAnalysisSettings)
			, bAnalysisCanceled(MakeShared<std::atomic<bool>>(false))
		{
			Reports.SetNum(Sounds.Num());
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
			return Private::AnalyzeRenderedSoundsName;
		}

	protected:
		virtual void OnRendered(int32 Index, FSoundRender& Render) override
		{
			// Speaker positions for more channels would need the device's layout, which the render doesn't carry.
			const int32 NumChannels = Render.GetNumChannels();
			if (NumChannels < 1 || NumChannels > 2)
			{
				Failures.Add({ Index, FString::Printf(TEXT("rendered %d channels, and only mono and stereo renders can be measured"), NumChannels) });
				return;
			}
			const int32 SampleRate = Render.GetSampleRate();
			if (SampleRate <= 0)
			{
				Failures.Add({ Index, FString::Printf(TEXT("rendered at a sample rate of %d"), SampleRate) });
				return;
			}

			TSharedRef<FRenderAnalysis> Analysis = MakeShared<FRenderAnalysis>();
			Analysis->Samples = Render.TakeSamples();
			Analysis->SampleRate = static_cast<float>(SampleRate);
			if (NumChannels == 1)
			{
				Analysis->ChannelOrder = { SPEAKER_FrontLeft };
			}
			else
			{
				Analysis->ChannelOrder = { SPEAKER_FrontLeft, SPEAKER_FrontRight };
			}
			Analysis->OnsetSettings = MakeOnsetSettings(AnalysisSettings, Analysis->SampleRate, NumChannels);

			UE::Tasks::FTask Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Analysis, AnalysisSettings = AnalysisSettings, bCanceled = bAnalysisCanceled]()
			{
				// Nothing in the mixer replaces NaN or infinity, and the measurements would read them as silence.
				Analysis->NumNonFiniteSamples = Algo::CountIf(Analysis->Samples, [](float Sample) { return !FMath::IsFinite(Sample); });
				if (Analysis->NumNonFiniteSamples == 0)
				{
					const FOnsetNRTSettings* OnsetSettings = Analysis->OnsetSettings.GetPtrOrNull();
					Analysis->bAnalyzed = Analyze(Analysis->Samples, Analysis->SampleRate, Analysis->ChannelOrder, false, AnalysisSettings, OnsetSettings, *bCanceled, Analysis->Report);
				}
				Analysis->Samples.Empty();
			});
			InFlight.Add({ Index, MoveTemp(Analysis), MoveTemp(Task) });
		}

		virtual void Complete() override
		{
			if (Failures.IsEmpty())
			{
				ReportsResult->SetValue(MoveTemp(Reports));
				return;
			}
			Result->SetError(FString::Printf(TEXT("%s: %s"), GetFunctionName(), *DescribeFailures()));
		}

		virtual void CollectFinishedTasks() override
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
					FAudioAnalysisReport& Report = Reports[Item.Index];
					Report = MoveTemp(Item.Analysis->Report);
					Report.Sound = Sounds[Item.Index].Get();
					Report.bRendered = true;
				}
				else if (Item.Analysis->NumNonFiniteSamples > 0)
				{
					Failures.Add({ Item.Index, FString::Printf(TEXT("rendered %lld samples that aren't finite numbers (NaN or infinity), so it couldn't be measured"), Item.Analysis->NumNonFiniteSamples) });
				}
				else if (!bAnalysisCanceled->load())
				{
					// Analyze stops early only when canceled; anything else would leave an empty report in a successful result.
					Failures.Add({ Item.Index, TEXT("couldn't be measured") });
				}
				InFlight.RemoveAtSwap(ItemIndex);
			}
		}

		virtual bool HasRunningTasks() const override
		{
			return !InFlight.IsEmpty();
		}

		// Renders don't wait for the measurements, so this bounds the memory held by renders waiting to be measured (a
		// 600 s stereo render is about 230 MB). Renders run one at a time, so more in flight wouldn't make the call faster.
		virtual bool CanStartRender() const override
		{
			constexpr int32 MaxInFlight = 2;
			return InFlight.Num() < MaxInFlight;
		}

		virtual void OnCanceled() override
		{
			bAnalysisCanceled->store(true);
		}

	private:
		// One render and its report, shared with the task that measures it.
		struct FRenderAnalysis
		{
			Audio::FAlignedFloatBuffer Samples;
			float SampleRate = 0.f;
			TArray<EAudioSpeakers> ChannelOrder;
			TOptional<FOnsetNRTSettings> OnsetSettings;
			FAudioAnalysisReport Report;
			int64 NumNonFiniteSamples = 0;
			bool bAnalyzed = false;
		};

		struct FInFlight
		{
			int32 Index = INDEX_NONE;
			TSharedRef<FRenderAnalysis> Analysis;
			UE::Tasks::FTask Task;
		};

		// Kept alive by Result.
		UAudioAnalysisReportsResult* ReportsResult = nullptr;
		FAudioAnalysisSettings AnalysisSettings;
		TSharedRef<std::atomic<bool>> bAnalysisCanceled;
		TArray<FInFlight> InFlight;
		TArray<FAudioAnalysisReport> Reports;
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
	AddAnalysisSettingsProblems(Settings, Problems);
	for (int32 Index = 0; Index < Waves.Num(); ++Index)
	{
		AddWaveProblem(Waves[Index], FString::Printf(TEXT("Waves[%d]"), Index), Problems, TEXT(" (AnalyzeRenderedSounds measures what it plays)"));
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

UAudioRenderResult* UAudioAnalysisSubsystem::RenderSounds(const TArray<USoundBase*>& Sounds, const FAudioRenderSettings& Settings, const FString& DestinationFolder)
{
	using namespace Audio::AnalysisSubsystem;
	using namespace UE::Audio::EditorScripting;

	if (bIsShuttingDown)
	{
		RaiseError(Private::RenderSoundsName, TEXT("the editor is shutting down"));
		return nullptr;
	}

	TArray<FString> Problems;
	AddRenderSettingsProblems(Settings, Problems);

	const bool bCreateAssets = !DestinationFolder.IsEmpty();
	FString PackagePath;
	if (bCreateAssets)
	{
		PackagePath = ToInternalPath(DestinationFolder);
		FText Reason;
		if (!FPackageName::IsValidLongPackageName(PackagePath / TEXT("R"), false, &Reason))
		{
			Problems.Add(FString::Printf(TEXT("DestinationFolder '%s' is not a valid folder: %s"), *DestinationFolder, *Reason.ToString()));
		}
	}

	AddRenderSoundProblems(Sounds, Settings, bCreateAssets ? ERenderOutput::Assets : ERenderOutput::Transient, Problems);

	if (!Problems.IsEmpty())
	{
		RaiseError(Private::RenderSoundsName, FString::Join(Problems, TEXT("; ")));
		return nullptr;
	}

	if (bCreateAssets && !(CheckCanCreateAssetClass(Private::RenderSoundsName, USoundWave::StaticClass()) && CheckCanWriteFolder(Private::RenderSoundsName, PackagePath)))
	{
		return nullptr;
	}

	UAudioRenderResult* Result = NewObject<UAudioRenderResult>();
	if (Sounds.IsEmpty())
	{
		Result->SetValue({});
		return Result;
	}

	AddJob(MakeShared<FRenderSoundsJob>(Result, Sounds, Settings, PackagePath));
	return Result;
}

UAudioAnalysisReportsResult* UAudioAnalysisSubsystem::AnalyzeRenderedSounds(const TArray<USoundBase*>& Sounds, const FAudioRenderSettings& RenderSettings, const FAudioAnalysisSettings& Settings)
{
	using namespace Audio::AnalysisSubsystem;
	using namespace UE::Audio::EditorScripting;

	if (bIsShuttingDown)
	{
		RaiseError(Private::AnalyzeRenderedSoundsName, TEXT("the editor is shutting down"));
		return nullptr;
	}

	TArray<FString> Problems;
	AddRenderSettingsProblems(RenderSettings, Problems);
	AddAnalysisSettingsProblems(Settings, Problems);
	AddRenderSoundProblems(Sounds, RenderSettings, ERenderOutput::Transient, Problems);

	if (!Problems.IsEmpty())
	{
		RaiseError(Private::AnalyzeRenderedSoundsName, FString::Join(Problems, TEXT("; ")));
		return nullptr;
	}

	UAudioAnalysisReportsResult* Result = NewObject<UAudioAnalysisReportsResult>();
	if (Sounds.IsEmpty())
	{
		Result->SetValue({});
		return Result;
	}

	AddJob(MakeShared<FAnalyzeRenderedSoundsJob>(Result, Sounds, RenderSettings, Settings));
	return Result;
}
