// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "MetasoundGenerator.h"
#include "DSP/AudioBufferLifetime.h"

#include "AudioParameter.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundDynamicOperatorTransactor.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundGeneratorBuilder.h"
#include "MetasoundGeneratorModuleImpl.h"
#include "MetasoundOperatorBuilder.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundOutputNode.h"
#include "MetasoundOperatorCache.h"
#include "MetasoundParameterTransmitter.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundRouter.h"
#include "MetasoundThreadLocalDebug.h"
#include "MetasoundTrace.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertexData.h"
#include "Analysis/MetasoundFrontendAnalyzerFactory.h"
#include "Analysis/MetasoundFrontendAnalyzerRegistry.h"
#include "Analysis/MetasoundFrontendVertexAnalyzer.h"
#include "DSP/FloatArrayMath.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "AutoRTFM.h"
#include "ChannelAgnostic/ChannelAgnosticTranscoding.h"
#include "ChannelAgnostic/ChannelAgnosticTypeUtils.h"
#include "ProfilingDebugging/AssetMetadataTrace.h"

#ifndef ENABLE_METASOUNDGENERATOR_INVALID_SAMPLE_VALUE_LOGGING 
#define ENABLE_METASOUNDGENERATOR_INVALID_SAMPLE_VALUE_LOGGING !UE_BUILD_SHIPPING
#endif

CSV_DECLARE_CATEGORY_MODULE_EXTERN(METASOUNDGRAPHCORE_API, Audio_Metasound);
LLM_DEFINE_TAG(Audio_MetaSound_Generator_Execute);

namespace Metasound
{
	namespace ConsoleVariables
	{
		static bool bEnableAsyncMetaSoundGeneratorBuilder = true;
		static bool bEnableExperimentalAutoCachingForOneShotOperators = false;
		static bool bEnableExperimentalAutoCachingForAllOperators = false;
		static bool bEnableParameterQueueSingleConsumerGuard = true;
#if ENABLE_METASOUNDGENERATOR_INVALID_SAMPLE_VALUE_LOGGING
		static bool bEnableMetaSoundGeneratorNonFiniteLogging = false;
		static bool bEnableMetaSoundGeneratorInvalidSampleValueLogging = false;
		static float MetasoundGeneratorSampleValueThreshold = 2.f;
#endif // if ENABLE_METASOUNDGENERATOR_INVALID_SAMPLE_VALUE_LOGGING
	}

	namespace MetasoundGeneratorPrivate
	{
#if ENABLE_METASOUNDGENERATOR_INVALID_SAMPLE_VALUE_LOGGING
		void LogInvalidAudioSampleValues(const FTopLevelAssetPath& InAssetPath, const TArray<FAudioBufferReadRef>& InAudioBuffers)
		{
			if (ConsoleVariables::bEnableMetaSoundGeneratorNonFiniteLogging || ConsoleVariables::bEnableMetaSoundGeneratorInvalidSampleValueLogging)
			{
				const int32 NumChannels = InAudioBuffers.Num();

				// Check outputs for non finite values if any sample value logging is enabled.
				for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ChannelIndex++)
				{
					const TArrayView<const float> ChannelView = InAudioBuffers[ChannelIndex]->GetView();
					const int32 Num = ChannelView.Num();
					const float* Data = ChannelView.GetData();

					for (int32 i = 0; i < Num; i++)
					{
						if (!FMath::IsFinite(Data[i]))
						{
							UE_LOGF(LogMetaSound, Error, "Found non-finite sample (%f) in channel %d of MetaSound %ls", Data[i], ChannelIndex, *InAssetPath.ToString());
							break;
						}
					}

					// Only check threshold if explicitly enabled
					if (ConsoleVariables::bEnableMetaSoundGeneratorInvalidSampleValueLogging)
					{
						const float Threshold = FMath::Abs(ConsoleVariables::MetasoundGeneratorSampleValueThreshold);
						const float MaxAbsValue = Audio::ArrayMaxAbsValue(ChannelView);
						if (MaxAbsValue > Threshold)
						{
							UE_LOGF(LogMetaSound, Warning, "Found sample (absolute value: %f) exceeding threshold (%f) in channel %d of MetaSound %ls", MaxAbsValue, Threshold, ChannelIndex, *InAssetPath.ToString());
						}
					}
				}
			}
		}
#endif // if ENABLE_METASOUNDGENERATOR_INVALID_SAMPLE_VALUE_LOGGING

		struct FRenderTimer
		{
			FRenderTimer(const FOperatorSettings& InSettings, double InAnalysisDuration)
			{
				// Use single pole IIR filter to smooth data.
				
				const double AnalysisAudioFrameCount = FMath::Max(1.0, InAnalysisDuration * InSettings.GetSampleRate());
				const double AnalysisRenderBlockCount = FMath::Max(1.0, AnalysisAudioFrameCount / FMath::Max(1, InSettings.GetNumFramesPerBlock()));
				const double DigitalCutoff = 1. / AnalysisRenderBlockCount;

				SmoothingAlpha = 1. - FMath::Exp(-UE_PI * DigitalCutoff);
				SmoothingAlpha = FMath::Clamp(SmoothingAlpha, 0.0, 1.0 - UE_DOUBLE_SMALL_NUMBER);
				SecondsOfAudioProducedPerBlock = static_cast<double>(InSettings.GetNumFramesPerBlock()) / FMath::Max(1., static_cast<double>(InSettings.GetSampleRate()));
			}

			double UpdateCPUCoreUtilization()
			{
				double CPUSecondsToRenderBlock = FPlatformTime::ToSeconds64(AccumulatedCycles);
				if (CPUSecondsToRenderBlock > 0.0)
				{
					double NewCPUUtil = CPUSecondsToRenderBlock / SecondsOfAudioProducedPerBlock;
					if (CPUCoreUtilization >= 0.0)
					{
						CPUCoreUtilization = SmoothingAlpha * NewCPUUtil + (1. - SmoothingAlpha) * CPUCoreUtilization;
					}
					else
					{
						CPUCoreUtilization = NewCPUUtil;
					}
				}
				AccumulatedCycles = 0;
				return CPUCoreUtilization;
			}

			FORCEINLINE void AccumulateCycles(uint64 Cycles)
			{
				AccumulatedCycles += Cycles;
			}

		private:
			uint64 AccumulatedCycles = 0;
			double CPUCoreUtilization = -1.0;
			double SmoothingAlpha = 1.0;
			double SecondsOfAudioProducedPerBlock = 0.0;
		};

		struct FBlockRenderScope
		{
			FBlockRenderScope(FRenderTimer* InTimer)
			: Timer(InTimer)
			{
				StartCycle = FPlatformTime::Cycles64();
			}

			~FBlockRenderScope()
			{
				uint64 EndCycle = FPlatformTime::Cycles64();
				if (Timer)
				{
					Timer->AccumulateCycles(EndCycle - StartCycle);
				}
			}
			
		private:
			uint64 StartCycle = 0;
			FRenderTimer* Timer = nullptr;
		};

#ifndef ENABLE_METASOUND_CONSTANT_OUTPUT_VERTEX_ERROR_LOG
#define ENABLE_METASOUND_CONSTANT_OUTPUT_VERTEX_ERROR_LOG DO_CHECK
#endif

#if ENABLE_METASOUND_CONSTANT_OUTPUT_VERTEX_ERROR_LOG
		// Check whether a vertex name represents an output audio buffer. MetaSound
		// Generators cannot dynamically update their output audio buffers. This
		// check is here to inform future developers of this limitation.
		static const FLazyName ParameterNameComponentUE = "UE";
		static const FLazyName ParameterNameComponentOutputFormat = "OutputFormat";
		bool IsAudioOutputVertex(const FVertexName& InVertexName)
		{
			FName Namespace;
			FName Remaining;
			Audio::FParameterPath::SplitName(InVertexName, Namespace, Remaining);
			if (ParameterNameComponentUE == Namespace)
			{
				FName Group;
				FName Name;
				Audio::FParameterPath::SplitName(Remaining, Group, Name);
				return (ParameterNameComponentOutputFormat == Name);
			}
			return false;
		}

		void LogErrorIfIsAudioVertex(const FVertexName& InVertexName, const TCHAR* Message)
		{
			if (IsAudioOutputVertex(InVertexName))
			{
				UE_LOGF(LogMetaSound, Error, "Cannot modify vertex %ls. %ls", *InVertexName.ToString(), Message);
			}
		};
#else
		void LogErrorIfIsAudioVertex(const FVertexName& InVertexName, const TCHAR* Message)
		{
		}
#endif
	}	
}

FAutoConsoleVariableRef CVarMetaSoundEnableAsyncGeneratorBuilder(
	TEXT("au.MetaSound.EnableAsyncGeneratorBuilder"),
	Metasound::ConsoleVariables::bEnableAsyncMetaSoundGeneratorBuilder,
	TEXT("Enables async building of FMetaSoundGenerators\n")
	TEXT("Default: true"),
	ECVF_Default);

FAutoConsoleVariableRef CVarMetaSoundEnableExperimentalAutoCachingForOneShotOperators(
	TEXT("au.MetaSound.Experimental.EnableAutoCachingForOneShotOperators"),
	Metasound::ConsoleVariables::bEnableExperimentalAutoCachingForOneShotOperators,
	TEXT("Enables auto-caching of MetaSound operators using the OneShot source interface.\n")
	TEXT("(see MetasoundOperatorCacheSubsystem.h for manual path).\n")
	TEXT("Default: false"),
	ECVF_Default);

FAutoConsoleVariableRef CVarMetaSoundEnableExperimentalAutoCachingForAllOperators(
	TEXT("au.MetaSound.Experimental.EnableAutoCachingForAllOperators"),
	Metasound::ConsoleVariables::bEnableExperimentalAutoCachingForAllOperators,
	TEXT("Enables auto-caching of all MetaSound operators.\n")
	TEXT("(see MetasoundOperatorCacheSubsystem.h for manual path).\n")
	TEXT("Default: false"),
	ECVF_Default);

static bool bMetaSoundReleaseGraphDataOnSetGraph = true;
FAutoConsoleVariableRef CVarMetaSoundReleaseGraphDataOnSetGraph(
	TEXT("au.MetaSound.ReleaseGraphDataOnSetGraph"),
	bMetaSoundReleaseGraphDataOnSetGraph,
	TEXT("SetGraph destroys the consumed FMetasoundGeneratorData immediately instead of leaving it live\n")
	TEXT("Default: true (set false to restore the previous behavior)"),
	ECVF_Default);

static bool bMetaSoundSweepAudioBufferTableAtEndOfBlock = false;
FAutoConsoleVariableRef CVarMetaSoundSweepAudioBufferTableAtEndOfBlock(
	TEXT("au.AudioBuffer.SweepAtEndOfBlock"),
	bMetaSoundSweepAudioBufferTableAtEndOfBlock,
	TEXT("A generator returns its buffer table rows at the end of each block as well as the start of the next, keeping only its graph outputs' rows between blocks. Read every block.\n")
	TEXT("Default: false"),
	ECVF_Default);

FAutoConsoleVariableRef CVarMetaSoundEnableParameterQueueSingleConsumerGuard(
	TEXT("au.MetaSound.Parameter.EnableSingleConsumerGuard"),
	Metasound::ConsoleVariables::bEnableParameterQueueSingleConsumerGuard,
	TEXT("A generator skips draining a parameter queue that another generator is draining.\n")
	TEXT("Read when a generator initializes, so a change affects only new generators.\n")
	TEXT("Default: true"),
	ECVF_Default);

#if ENABLE_METASOUNDGENERATOR_INVALID_SAMPLE_VALUE_LOGGING

FAutoConsoleVariableRef CVarMetaSoundEnableGeneratorNonFiniteLogging(
	TEXT("au.MetaSound.EnableGeneratorNonFiniteLogging"),
	Metasound::ConsoleVariables::bEnableMetaSoundGeneratorNonFiniteLogging,
	TEXT("Enables logging of non-finite (NaN/inf) audio samples values produced from a FMetaSoundGenerator\n")
	TEXT("Default: false"),
	ECVF_Default);

FAutoConsoleVariableRef CVarMetaSoundEnableGeneratorInvalidSampleValueLogging(
	TEXT("au.MetaSound.EnableGeneratorInvalidSampleValueLogging"),
	Metasound::ConsoleVariables::bEnableMetaSoundGeneratorInvalidSampleValueLogging,
	TEXT("Enables logging of audio samples values produced from a FMetaSoundGenerator which exceed the absolute sample value threshold\n")
	TEXT("Default: false"),
	ECVF_Default);

FAutoConsoleVariableRef CVarMetaSoundGeneratorSampleValueThrehshold(
	TEXT("au.MetaSound.GeneratorSampleValueThreshold"),
	Metasound::ConsoleVariables::MetasoundGeneratorSampleValueThreshold,
	TEXT("If invalid sample value logging is enabled, this sets the maximum abs value threshold for logging samples\n")
	TEXT("Default: 2.0"),
	ECVF_Default);

#endif // if !UE_BUILD_SHIPPING

namespace Metasound
{
	namespace MetasoundGeneratorPrivate
	{
		bool HasOneShotInterface(const FVertexInterface& Interface)
		{
			return Interface.GetOutputInterface().Contains(Frontend::SourceOneShotInterface::Outputs::OnFinished);
		}

		// Only the two types that take a buffer table hold rows, matched the way the builder finds the generator's outputs.
		void SetRetained(const FAnyDataReference& InOutputRef, const bool bInRetained)
		{
			if (!InOutputRef.CanReceiveAudioBufferTable())
			{
				return;
			}

			const FName& TypeName = InOutputRef.GetDataTypeName();
			if (TypeName == GetMetasoundDataTypeName<FAudioBuffer>())
			{
				static_cast<FAudioBuffer*>(InOutputRef.GetRaw())->SetRetained(bInRetained);
			}
			else if (IsCastable(TypeName, GetMetasoundDataTypeName<FChannelAgnosticType>()))
			{
				PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
				static_cast<FChannelAgnosticType*>(InOutputRef.GetRaw())->SetRetained(bInRetained);
				PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			}
		}
	}

	void FGeneratorInitParams::Reset(FGeneratorInitParams& InParams)
	{
		InParams.Environment = {};
		InParams.AssetPath = {};
		InParams.AudioOutputNames = {};
		InParams.DefaultParameters = {};
		InParams.DataChannel.Reset();
		InParams.GraphRenderCost.Reset();
		InParams.SourceFormatName = NAME_None;
		InParams.AudioDeviceID = static_cast<Audio::FDeviceId>(INDEX_NONE);
	}

	void FMetasoundDynamicGraphGeneratorInitParams::Reset(FMetasoundDynamicGraphGeneratorInitParams& InParams)
	{
		FGeneratorInitParams::Reset(InParams);
		InParams.TransformQueue.Reset();
	}

	FMetasoundGenerator::FMetasoundGenerator(const FOperatorSettings& InOperatorSettings)
		: OperatorSettings(InOperatorSettings)
#if ENABLE_METASOUND_GENERATOR_INSTANCE_COUNTING
		, InstanceCounter(FModuleManager::GetModuleChecked<FMetasoundGeneratorModule>("MetasoundGenerator").GetOperatorInstanceCounterManager())
#endif // if ENABLE_METASOUND_GENERATOR_INSTANCE_COUNTING
		, OnFinishedTriggerRef(FTriggerWriteRef::CreateNew(InOperatorSettings))
#if ENABLE_METASOUND_GENERATOR_RENDER_TIMING
		, bDoRuntimeRenderTiming(1)
#endif // ENABLE_METASOUND_GENERATOR_RENDER_TIMING
		, NumFramesPerExecute(InOperatorSettings.GetNumFramesPerBlock())
	{
	}

	FMetasoundGenerator::~FMetasoundGenerator()
	{
		// Remove routing for parameter packs
		ParameterPackReceiver.Reset();
		FDataTransmissionCenter::Get().UnregisterDataChannelIfUnconnected(ParameterPackSendAddress);
	}

	FDelegateHandle FMetasoundGenerator::AddGraphSetCallback(FOnSetGraph::FDelegate&& Delegate)
	{
		FScopeLock SetPendingGraphLock(&PendingGraphMutex);
		// If we already have a graph give the delegate an initial call
		if (!bIsNewGraphPending && !bIsWaitingForFirstGraph)
		{
			Delegate.ExecuteIfBound();
		}
		return OnSetGraph.Add(Delegate);
	}

	// Clamp a channel count to the nearest mixer-compatible value (1, 2, 4, 6, 8).
	static int32 ClampToMixerChannelCount(int32 InChannels)
	{
		if (InChannels <= 1) return 1;
		if (InChannels <= 2) return 2;
		if (InChannels <= 4) return 4;
		if (InChannels <= 6) return 6;
		return 8;
	}

	// Resolve the mixer-compatible channel count from a CAT SourceFormatName.
	static int32 ResolveNumChannelsFromFormat(FName InSourceFormatName)
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		if (const Audio::FChannelTypeFamily* Found = Audio::GetChannelRegistry().FindChannel(InSourceFormatName))
		{
			return ClampToMixerChannelCount(Found->NumChannels());
		}
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		UE_LOGF(LogMetaSound, Warning, "CAT format '%ls' not found in channel registry; defaulting to stereo.", *InSourceFormatName.ToString());
		return 2;
	}

	void FMetasoundGenerator::InitBase(FGeneratorInitParams& InInitParams)
	{
		AssetPath = InInitParams.AssetPath;
		SourceFormatName = InInitParams.SourceFormatName;

		if (!SourceFormatName.IsNone())
		{
			// CAT path: derive mixer-compatible channel count from format name.
			NumChannels = ResolveNumChannelsFromFormat(SourceFormatName);
		}
		else
		{
			// Discrete path: channel count equals number of audio output vertices.
			NumChannels = InInitParams.AudioOutputNames.Num();
		}
		NumSamplesPerExecute = NumChannels * NumFramesPerExecute;

#if ENABLE_METASOUND_GENERATOR_INSTANCE_COUNTING
		InstanceCounter.Init(AssetPath);
#endif // if ENABLE_METASOUND_GENERATOR_INSTANCE_COUNTING

		// Data channels
		ParameterChannel = InInitParams.DataChannel;
		bUseParameterGate = ConsoleVariables::bEnableParameterQueueSingleConsumerGuard;

		// Create the routing for parameter packs
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		ParameterPackSendAddress = UMetasoundParameterPack::CreateSendAddressFromEnvironment(InInitParams.Environment);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
		ParameterPackReceiver = FDataTransmissionCenter::Get().RegisterNewReceiver<FMetasoundParameterStorageWrapper>(ParameterPackSendAddress, FReceiverInitParams{ OperatorSettings });

		// Get a pooled table.
		Audio::FAudioBufferTable* AcquiredTable = GetOrCreateBufferTable(InInitParams.OperatorSettings, AssetPath.GetAssetName());
		
		// Override the table on the init params.
		InInitParams.OperatorSettings.SetAudioBufferTable(AcquiredTable);

		// The builder uses the generator's own settings, not the init params'.
		OperatorSettings.SetAudioBufferTable(AcquiredTable);
	}

	bool FMetasoundGenerator::RemoveGraphSetCallback(const FDelegateHandle& Handle)
	{
		return OnSetGraph.Remove(Handle);
	}

	void FMetasoundGenerator::SetPendingGraph(TUniquePtr<MetasoundGeneratorPrivate::FMetasoundGeneratorData>&& InData, bool bTriggerGraph)
	{
		FScopeLock SetPendingGraphLock(&PendingGraphMutex);
		{
			PendingGraphData = MoveTemp(InData);
			bPendingGraphTrigger = bTriggerGraph;
			bIsNewGraphPending = true;
		}
	}

	void FMetasoundGenerator::SetPendingGraphBuildFailed()
	{
		FScopeLock SetPendingGraphLock(&PendingGraphMutex);
		{
			PendingGraphData.Reset();
			bPendingGraphTrigger = false;
			bIsNewGraphPending = true;
		}
	}

	bool FMetasoundGenerator::UpdateGraphIfPending()
	{
		FScopeLock GraphLock(&PendingGraphMutex);
		if (bIsNewGraphPending)
		{
			SetGraph(MoveTemp(PendingGraphData), bPendingGraphTrigger);
			bIsNewGraphPending = false;
			return true;
		}

		return false;
	}

	// The generator reads every graph output itself, so it counts as one more consumer than the builder
	// saw. Paired with the -1 before an operator goes back to the cache: without that, each reuse ran
	// SetGraph again and added another.
	void FMetasoundGenerator::BufferTableAdjustGraphOutputConsumers(int32 InDelta)
	{
		// Every table-capable graph output, not only the ones interleaved every block - side data the host
		// may fetch counts too. Over-counting only costs a fast path; under-counting lets a row be
		// claimed while the generator still reads it. Deduped on the object, like the builder does.
		TSet<const void*> CountedObjects;

		for (const VertexDataPrivate::FOutputBinding& Binding : VertexInterfaceData.GetOutputs())
		{
			const FAnyDataReference* OutputRef = Binding.GetDataReference();
			if (nullptr == OutputRef)
			{
				continue;
			}

			bool bAlreadyCounted = false;
			CountedObjects.Add(OutputRef->GetRaw(), &bAlreadyCounted);
			if (bAlreadyCounted)
			{
				continue;
			}

			// Zero means unknown, so leave it alone.
			const int32 PredictedConsumers = OutputRef->GetPredictedConsumers();
			if (PredictedConsumers > 0)
			{
				OutputRef->SetPredictedConsumers(PredictedConsumers + InDelta);
			}
		}
	}

	// Set regardless of the sweep cvar, so flipping it needs no rebuild.
	void FMetasoundGenerator::BufferTableSetGraphOutputsRetained(bool bInRetained)
	{
		for (const VertexDataPrivate::FOutputBinding& Binding : VertexInterfaceData.GetOutputs())
		{
			if (const FAnyDataReference* OutputRef = Binding.GetDataReference())
			{
				MetasoundGeneratorPrivate::SetRetained(*OutputRef, bInRetained);
			}
		}
	}

	TArray<FAnyDataReference> FMetasoundGenerator::BufferTableGatherRetainedGraphOutputs() const
	{
		// Copied, because replacing the outputs can drop the last reference to an old object.
		TArray<FAnyDataReference> Outputs;
		for (const VertexDataPrivate::FOutputBinding& Binding : VertexInterfaceData.GetOutputs())
		{
			if (const FAnyDataReference* OutputRef = Binding.GetDataReference(); OutputRef != nullptr && OutputRef->CanReceiveAudioBufferTable())
			{
				Outputs.Add(*OutputRef);
			}
		}
		return Outputs;
	}

	void FMetasoundGenerator::BufferTableUpdateRetainedGraphOutputs(TConstArrayView<FAnyDataReference> InPreviousOutputs)
	{
		// One edit can replace more than the vertex it names, so the whole old set is compared with the new one.
		TSet<const void*> CurrentObjects;
		for (const VertexDataPrivate::FOutputBinding& Binding : VertexInterfaceData.GetOutputs())
		{
			if (const FAnyDataReference* OutputRef = Binding.GetDataReference())
			{
				CurrentObjects.Add(OutputRef->GetRaw());
				MetasoundGeneratorPrivate::SetRetained(*OutputRef, true);
			}
		}

		// One data object can back several outputs, so an old one keeps its flag while any output still binds it.
		for (const FAnyDataReference& PreviousRef : InPreviousOutputs)
		{
			if (!CurrentObjects.Contains(PreviousRef.GetRaw()))
			{
				MetasoundGeneratorPrivate::SetRetained(PreviousRef, false);
			}
		}
	}

	Audio::FAudioBufferTable* FMetasoundGenerator::GetOrCreateBufferTable(const FOperatorSettings& InSettings, FName InOwner)
	{
		static constexpr int32 ProvisionalNumRows = 64;

		if (BufferTable.IsValid())
		{
			return BufferTable.Get();
		}

		// Leased even with au.AudioBuffer.UseTable off: CAT values have no storage without a table, and a node
		// that needs one can arrive after the build. Rows hold no samples until something writes.
		BufferTable = Audio::FAudioBufferTableRef::Acquire(ProvisionalNumRows, InSettings.GetNumFramesPerBlock(), InOwner);

		UE_LOGF(LogMetaSound, Verbose, "BufferTable: acquired table %llu for '%ls', %d rows of %d frames",
			static_cast<unsigned long long>(BufferTable->GetTableId()), *InOwner.ToString(), ProvisionalNumRows, InSettings.GetNumFramesPerBlock());

		return BufferTable.Get();
	}

	void FMetasoundGenerator::SetGraph(TUniquePtr<MetasoundGeneratorPrivate::FMetasoundGeneratorData>&& InData, bool bTriggerGraph)
	{
		if (!InData.IsValid())
		{
			return;
		}

		// Usually a no-op, since Init made the table. Covers a path that skipped Init, before the CAT mixer output uses it.
		OperatorSettings.SetAudioBufferTable(GetOrCreateBufferTable(InData->OperatorSettings, AssetPath.GetAssetName()));

		// Copy off all vertex interface data
		VertexInterfaceData = MoveTemp(InData->VertexInterfaceData);

		GraphOutputAudio.Reset();
		GraphCatOutput.Reset();

		if (InData->OutputChannelAgnosticRef.IsSet())
		{
			// The MixerOutput must be a format AudioMixer supports (1/2/4/6/8 channels).
			// SourceFormatName carries the CAT format identity for the graph side (via Environment),
			// but the mixer-facing output is always determined from NumChannels (already clamped to
			// mixer-compatible values). This is intentionally lossy — the transcoder handles the
			// conversion from whatever the graph produces to the mixer's discrete format.
			//
			// IMPORTANT: Do NOT early-return from this block. SetGraph must complete operator
			// installation below regardless of CAT setup success. Early returns after buffer
			// resets and MoveTemp leave the generator in a stranded partial-init state with
			// no retry path (the pending graph has already been consumed).
			const TSharedPtr<const Audio::FDiscreteChannelTypeFamily> MixerFormat =
				Audio::FChannelAgnosticUtils::FindDiscreteFormatFromNumChannels(NumChannels);
			const Audio::FChannelTypeFamily* MixerChannel = nullptr;
			if (MixerFormat.IsValid())
			{
				MixerChannel = Audio::GetChannelRegistry().FindConcreteChannel(MixerFormat->GetName());
			}

			if (ensureMsgf(MixerChannel, TEXT("Failed to resolve mixer channel format for %d channels. CAT output will be silent."), NumChannels))
			{
				// Check if the graph output format already matches the mixer format.
				// If so, skip the intermediate buffer and transcoder entirely — just interleave
				// directly from the graph output. This avoids allocating a redundant MixerOutput
				// buffer and a no-op memcpy transcode on every block. (Addresses Phil Popp's
				// memory bloat concern: most CAT sources output a mixer-compatible format.)
				const Audio::FChannelTypeFamily& GraphOutputType = InData->OutputChannelAgnosticRef->Get()->GetType();
				const bool bIdentity = (&GraphOutputType == MixerChannel) || (GraphOutputType.GetName() == MixerChannel->GetName());

				if (bIdentity)
				{
					// Identity: graph output IS the mixer format. No transcode, no extra buffer.
					GraphCatOutput.Emplace(FChannelAgnosticState{
						*InData->OutputChannelAgnosticRef,	// GraphOutput
						{},					// MixerOutput — not allocated
						{},					// Transcoder — not needed
						true					// bIdentityTranscode
					});
				}
				else
				{
					// Non-identity: allocate mixer buffer and resolve transcoder.
					// CAT has no inline storage, so without the table the transcode writes nothing.
					Audio::FChannelAgnosticType MixOut(*MixerChannel, NumFramesPerExecute, OperatorSettings.GetAudioBufferTable());
					Audio::ChannelAgnosticTranscoder::FTranscoder Transcoder = Audio::FTranscoderResolver::Resolve(
						GraphOutputType,
						{
							.ToType = MixOut.GetType(),
							.TranscodeMethod = Audio::EChannelTranscodeMethod::MixUpOrDown,
							.MixMethod = Audio::EChannelMapMonoUpmixMethod::EqualPower,
						});
					if (ensureMsgf(Transcoder.IsSet(), TEXT("Failed to resolve CAT transcoder from '%s' to '%s'. CAT output will be silent."),
						*GraphOutputType.GetName().ToString(), *MixerChannel->GetName().ToString()))
					{
						GraphCatOutput.Emplace(FChannelAgnosticState{
							*InData->OutputChannelAgnosticRef,	// GraphOutput
							MoveTemp(MixOut),			// MixerOutput
							MoveTemp(Transcoder),			// Transcoder
							false					// bIdentityTranscode
						});
					}
					// On transcoder failure: GraphCatOutput stays empty → InterleaveGeneratedAudio
					// skips CAT path → silence for this source, but generator completes init normally.
				}
			}
			// On MixerChannel failure: GraphCatOutput stays empty → silence, but generator init completes.
		}
		else if (InData->OutputBuffers.Num() == NumChannels)
		{
			if (InData->OutputBuffers.Num() > 0)
			{
				GraphOutputAudio.Append(InData->OutputBuffers.GetData(), InData->OutputBuffers.Num());
			}
		}
		else
		{
			int32 FoundNumChannels = InData->OutputBuffers.Num();

			UE_LOGF(LogMetaSound, Warning, "Metasound generator expected %d number of channels, found %d", NumChannels, FoundNumChannels);

			int32 NumChannelsToCopy = FMath::Min(FoundNumChannels, NumChannels);
			int32 NumChannelsToCreate = NumChannels - NumChannelsToCopy;

			if (NumChannelsToCopy > 0)
			{
				GraphOutputAudio.Append(InData->OutputBuffers.GetData(), NumChannelsToCopy);
			}
			for (int32 i = 0; i < NumChannelsToCreate; i++)
			{
				GraphOutputAudio.Add(TDataReadReference<FAudioBuffer>::CreateNew(InData->OperatorSettings));
			}
		}

		OnFinishedTriggerRef = InData->TriggerOnFinishRef;

		// The graph operator and graph audio output contain all the values needed
		// by the sound generator.
		RootExecuter.SetOperator(MoveTemp(InData->GraphOperator));


		// Validate that either discrete output buffers or CAT output is configured.
		// If CAT setup failed (ensureMsgf above), both may be empty — that's a valid
		// degraded state (silence), not a crash. Only assert if we have neither AND
		// NumChannels expects output (which would cause OOB in InterleaveGeneratedAudio).
		ensureMsgf(NumChannels == GraphOutputAudio.Num() || GraphCatOutput.IsSet() || NumChannels == 0,
			TEXT("MetaSound generator has %d expected channels but no audio output configured (GraphOutputAudio=%d, CatOutput=%s)"),
			NumChannels, GraphOutputAudio.Num(), GraphCatOutput.IsSet() ? TEXT("set") : TEXT("unset"));

		BufferTableAdjustGraphOutputConsumers(1);
		BufferTableSetGraphOutputsRetained(true);

		GraphAnalyzer = MoveTemp(InData->GraphAnalyzer);

		ParameterSetters = MoveTemp(InData->ParameterSetters);
		ParameterPackSetters = MoveTemp(InData->ParameterPackSetters);

		if (bTriggerGraph)
		{
			InData->TriggerOnPlayRef->TriggerFrame(0);
		}

		bIsWaitingForFirstGraph = false;
		OnSetGraph.Broadcast();

		for (const auto& Binding : VertexInterfaceData.GetInputs())
		{
			VertexInterfaceChangesSinceLastBroadcast.Add({ Binding.GetVertex().VertexName, EMetasoundFrontendClassType::Input, EVertexInterfaceChangeType::Added });
		}

		for (const auto& Binding : VertexInterfaceData.GetOutputs())
		{
			VertexInterfaceChangesSinceLastBroadcast.Add({ Binding.GetVertex().VertexName, EMetasoundFrontendClassType::Output, EVertexInterfaceChangeType::Added });
		}

		// Destroy the consumed graph data now, on this thread, while this generator owns
		// the installed operator. 
		if (bMetaSoundReleaseGraphDataOnSetGraph)
		{
			InData.Reset();
		}

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		bVertexInterfaceHasChanged.store(true);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	TUniquePtr<IOperator> FMetasoundGenerator::ReleaseGraphOperator()
	{
		return RootExecuter.ReleaseOperator();
	}

	FInputVertexInterfaceData FMetasoundGenerator::ReleaseInputVertexData()
	{
		return MoveTemp(VertexInterfaceData.GetInputs());
	}

	void FMetasoundGenerator::ClearGraph()
	{
		for (const auto& Binding : VertexInterfaceData.GetInputs())
		{
			VertexInterfaceChangesSinceLastBroadcast.Add({ Binding.GetVertex().VertexName, EMetasoundFrontendClassType::Input, EVertexInterfaceChangeType::Removed });
		}

		for (const auto& Binding : VertexInterfaceData.GetOutputs())
		{
			VertexInterfaceChangesSinceLastBroadcast.Add({ Binding.GetVertex().VertexName, EMetasoundFrontendClassType::Output, EVertexInterfaceChangeType::Removed });
		}

		BufferTableSetGraphOutputsRetained(false);
		RootExecuter.ReleaseOperator();
		if (BufferTable.IsValid())
		{
			BufferTable->ReleaseAllRows();
		}
		VertexInterfaceData = FVertexInterfaceData();
		GraphOutputAudio.Reset();
		GraphCatOutput.Reset();
		OnFinishedTriggerRef = TDataWriteReference<FTrigger>::CreateNew(OperatorSettings);
		GraphAnalyzer.Reset();
		OutputAnalyzers.Reset();
		ParameterSetters.Reset();
		ParameterPackSetters.Reset();

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		bVertexInterfaceHasChanged.store(true);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	void FMetasoundGenerator::QueueParameterPack(TSharedPtr<FMetasoundParameterPackStorage> ParameterPack)
	{
		// We can't start processing Metasound data until the Verse transaction completes, since it might be rolled back.
		UE_AUTORTFM_ONCOMMIT(this, ParameterPack)
		{
			ParameterPackQueue.Enqueue(ParameterPack);
		};
	}

	int32 FMetasoundGenerator::GetNumChannels() const
	{
		return NumChannels;
	}

	bool AnalyzerAddressesReferToSameGeneratorOutput(const Frontend::FAnalyzerAddress& Lhs, const Frontend::FAnalyzerAddress& Rhs)
	{
		return Lhs.OutputName == Rhs.OutputName && Lhs.AnalyzerName == Rhs.AnalyzerName;
	}
	
	void FMetasoundGenerator::AddOutputVertexAnalyzer(const Frontend::FAnalyzerAddress& AnalyzerAddress)
	{
		OutputAnalyzerModificationQueue.Enqueue([this, AnalyzerAddress]
		{
			const FAnyDataReference* OutputReference = VertexInterfaceData.GetOutputs().FindDataReference(AnalyzerAddress.OutputName);

			if (nullptr == OutputReference)
			{
				return;
			}

			TUniquePtr<Frontend::IVertexAnalyzer>* ExistingAnalyzer = OutputAnalyzers.FindByPredicate([AnalyzerAddress](const TUniquePtr<Frontend::IVertexAnalyzer>& Analyzer)
				{
					return AnalyzerAddressesReferToSameGeneratorOutput(AnalyzerAddress, Analyzer->GetAnalyzerAddress());
				});

			if (ExistingAnalyzer && ExistingAnalyzer->IsValid())
			{
				if (ExistingAnalyzer->Get()->GetDataReferenceId() != GetDataReferenceID(*OutputReference))
				{
					ExistingAnalyzer->Get()->SetDataReference(*OutputReference);
				}

				return;
			}
			
			const Frontend::IVertexAnalyzerFactory* Factory = Frontend::IVertexAnalyzerRegistry::Get().FindAnalyzerFactory(AnalyzerAddress.AnalyzerName);
			
			if (nullptr == Factory)
			{
				return;
			}
			
			TUniquePtr<Frontend::IVertexAnalyzer> Analyzer = Factory->CreateAnalyzer({ AnalyzerAddress, OperatorSettings, *OutputReference});
			
			if (nullptr == Analyzer)
			{
				return;
			}

			if (!Analyzer->OnOutputDataChanged.IsBound())
			{
				Analyzer->OnOutputDataChanged.BindLambda(
					[this, AnalyzerAddress](const FName AnalyzerOutputName, TSharedPtr<IOutputStorage> OutputData)
					{
						OnOutputChanged.Broadcast(
							AnalyzerAddress.AnalyzerName,
							AnalyzerAddress.OutputName,
							AnalyzerOutputName,
							OutputData);
					});
			}
			
			OutputAnalyzers.Emplace(MoveTemp(Analyzer));
		});
	}

	void FMetasoundGenerator::RemoveOutputVertexAnalyzer(const Frontend::FAnalyzerAddress& AnalyzerAddress)
	{
		OutputAnalyzerModificationQueue.Enqueue([this, AnalyzerAddress]
		{
			OutputAnalyzers.RemoveAll([AnalyzerAddress](const TUniquePtr<Frontend::IVertexAnalyzer>& Analyzer)
			{
				return AnalyzerAddressesReferToSameGeneratorOutput(AnalyzerAddress, Analyzer->GetAnalyzerAddress());
			});
		});
	}

	int32 FMetasoundGenerator::OnGenerateAudio(float* OutAudio, int32 NumSamplesRemaining)
	{
		METASOUND_LLM_SCOPE;
		METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE(MetasoundGenerator::OnGenerateAudio);
		CSV_SCOPED_TIMING_STAT(Audio_Metasound, OnGenerateAudio);

		ensureMsgf(NumSamplesRemaining >= NumSamplesPerExecute, TEXT("The internal buffer passed to the metasound generator must be at least as big as the metasound block size"));
		
		
		// Defer finishing the metasound generator one block
		if (bIsFinishTriggered)
		{
			bIsFinished = true;
		}

		if (NumSamplesRemaining <= 0)
		{
			return 0;
		}

		UpdateGraphIfPending();

		HandleRenderTimingEnableDisable();

		// Output silent audio if we're still building a graph
		if (bIsWaitingForFirstGraph)
		{
			METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("MetasoundGenerator::OnGenerateAudio::MissedRenderDeadline %s"), *AssetPath.GetAssetName().ToString()));
			CSV_CUSTOM_STAT(Audio_Metasound, WaitingForGraphBuildOnPlaybackCount, 1, ECsvCustomStatOp::Accumulate);
			FMemory::Memset(OutAudio, 0, sizeof(float)* NumSamplesRemaining);
			return NumSamplesRemaining;
		}

		// If no longer pending and executer is no-op, kill the MetaSound.
		// Covers case where there was an error when building, resulting in
		// Executer operator being assigned to NoOp.
		else if (RootExecuter.IsNoOp() || NumSamplesPerExecute < 1)
		{
			bIsFinished = true;
			FMemory::Memset(OutAudio, 0, sizeof(float) * NumSamplesRemaining);
			return NumSamplesRemaining;
		}

		// Modify the output analyzers as needed
		{
			while (TOptional<TUniqueFunction<void()>> ModFn = OutputAnalyzerModificationQueue.Dequeue())
			{
				(*ModFn)();
			}
		}

		// The generator only ever emits whole MetaSound blocks. We require the caller to request at least a
		// full block and return however many whole blocks we produced; A sub-block request simply renders
		// nothing this call and returns 0.
		int32 NumSamplesWritten = 0;

		while (NumSamplesRemaining >= NumSamplesPerExecute && bIsFinishTriggered == 0)
		{
			if (GraphRenderCost)
			{
				// Set all render node costs to zero to start
				GraphRenderCost->ResetNodeRenderCosts();
			}
			// Create a scoped timed section for the bulk of the processing...
			{
				MetasoundGeneratorPrivate::FBlockRenderScope RuntimelBlockRenderScope(RenderTimer.Get());

				if (BufferTable.IsValid())
				{
					BufferTable->RecycleAllRows();
				}

				LLM_SCOPE_BYTAG(Audio_MetaSound_Generator_Execute);
				
				ApplyPendingUpdatesToInputs();

				// Call metasound graph operator.
 				RootExecuter.Execute();
				
				// Check if generated finished during this execute call
				if (*OnFinishedTriggerRef)
				{
					FinishSample = FMath::Max(0, ((*OnFinishedTriggerRef)[0] * NumChannels));
				}

				// Loop condition guarantees a full block fits, so interleave straight into the output buffer.
				// This also covers the finishing block: AdvanceFinishCountdown() applies the end-of-sound state
				// machine in place, returning how many of this block's samples are real audio and zeroing the rest.
				float* OutBlock = &OutAudio[NumSamplesWritten];
				InterleaveGeneratedAudio(OutBlock);

				const int32 NumRealSamples = AdvanceFinishCountdown(NumSamplesPerExecute);
				if (NumRealSamples < NumSamplesPerExecute)
				{
					FMemory::Memzero(OutBlock + NumRealSamples, (NumSamplesPerExecute - NumRealSamples) * sizeof(float));
				}

				NumSamplesRemaining -= NumSamplesPerExecute;
				NumSamplesWritten += NumSamplesPerExecute;

				// Execute the output analyzers
				for (const TUniquePtr<Frontend::IVertexAnalyzer>& Analyzer : OutputAnalyzers)
				{
					Analyzer->Execute();
				}
			}

			// Don't time the graph analyzer. It is only used for graph visualization.

			if (GraphAnalyzer.IsValid())
			{
				GraphAnalyzer->Execute();
			}

			// Create a scoped timed section for the post processing...
			{
				MetasoundGeneratorPrivate::FBlockRenderScope RuntimelBlockRenderScope(RenderTimer.Get());
				RootExecuter.PostExecute();

				if (bMetaSoundSweepAudioBufferTableAtEndOfBlock && BufferTable.IsValid())
				{
					BufferTable->RecycleAllRows(Audio::ERecycleRows::KeepRetained);
				}
				if (BufferTable.IsValid())
				{
					// The resident-bytes stat is read between blocks, so this block's rows have to be in it by now.
					BufferTable->PublishCounters();
				}
			}

			// Update timer if there is one...
			if (RenderTimer)
			{
				RenderTime = RenderTimer->UpdateCPUCoreUtilization();
			}

			if (GraphRenderCost)
			{
				// Require the cost to be a minimum of 1. 
				RelativeRenderCost = FMath::Max(1.f, GraphRenderCost->ComputeGraphRenderCost());
			}

		}

		// A finished generator usually reaches no further boundary, so its warm rows go now rather than at Return. Its resident
		// rows stay: the host reads this block's outputs after the call.
		if (bIsFinishTriggered && BufferTable.IsValid())
		{
			BufferTable->ReleaseWarmRows();
		}

		// If the vertex interface changed, notify listeners
		if (!VertexInterfaceChangesSinceLastBroadcast.IsEmpty())
		{
			OnVertexInterfaceDataUpdated.Broadcast(VertexInterfaceData);
			OnVertexInterfaceDataUpdatedWithChanges.Broadcast(VertexInterfaceChangesSinceLastBroadcast);
			VertexInterfaceChangesSinceLastBroadcast.Empty();
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			bVertexInterfaceHasChanged.store(false);
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}

		return NumSamplesWritten;
	}

	int32 FMetasoundGenerator::GetDesiredNumSamplesToRenderPerCallback() const
	{
		return NumFramesPerExecute * NumChannels;
	}

	bool FMetasoundGenerator::IsFinished() const
	{
		return bIsFinished;
	}

	double FMetasoundGenerator::GetCPUCoreUtilization() const
	{
		return RenderTime;
	}

	float FMetasoundGenerator::GetRelativeRenderCost() const
	{
		return RelativeRenderCost;
	}

	int32 FMetasoundGenerator::AdvanceFinishCountdown(int32 InNumSamples)
	{
		// Already finished on a previous block -- none of these samples are real audio.
		if (bIsFinishTriggered)
		{
			return 0;
		}

		// No finish scheduled: the whole block is real audio.
		if (FinishSample == INDEX_NONE)
		{
			return InNumSamples;
		}

		// Finish scheduled but lands beyond this block: keep counting down and emit the full block.
		if (FinishSample > InNumSamples)
		{
			FinishSample -= InNumSamples;
			return InNumSamples;
		}

		// Finish lands within this block: emit FinishSample real samples, latch finished, zero the rest.
		const int32 NumRealSamples = FinishSample;
		bIsFinishTriggered = 1;
		FinishSample = INDEX_NONE;
		return NumRealSamples;
	}

	void FMetasoundGenerator::InterleaveGeneratedAudio(float* OutInterleaved)
	{
#if ENABLE_METASOUNDGENERATOR_INVALID_SAMPLE_VALUE_LOGGING
		MetasoundGeneratorPrivate::LogInvalidAudioSampleValues(AssetPath, GraphOutputAudio);
#endif // if ENABLE_METASOUNDGENERATOR_INVALID_SAMPLE_VALUE_LOGGING

		if (NumFramesPerExecute <= 0 || NumChannels <= 0)
		{
			return;
		}

		TStackAudioBufferViews<> ChannelViews;
		if (GraphCatOutput.IsSet())
		{
			// Pointer to the multi-mono data we'll interleave from.
			const Audio::FChannelAgnosticType* SourceData = nullptr;

			if (GraphCatOutput->bIdentityTranscode)
			{
				// Fast path: graph output format matches mixer format — no transcode needed,
				// no intermediate buffer allocated. Read directly from graph output.
				SourceData = GraphCatOutput->GraphOutput.operator->();
			}
			else
			{
				// Transcode path: graph output format differs from mixer format.
				// Convert into the pre-allocated MixerOutput buffer, then interleave from that.
				check(GraphCatOutput->MixerOutput.IsSet());
				Audio::FChannelAgnosticUtils::Transcode(GraphCatOutput->Transcoder, *GraphCatOutput->GraphOutput, GraphCatOutput->MixerOutput.GetValue());
				SourceData = &GraphCatOutput->MixerOutput.GetValue();
			}

			SourceData->GatherChannelViews(ChannelViews);
		}
		else
		{
			// Build stack array of these buffers as they can change in between calls.
			ChannelViews = MakeAudioBufferViews(GraphOutputAudio);
		}

		// Sized to the channel count the mixer asked for. The graph can produce fewer than that - a CAT
		// output whose transcoder failed to resolve leaves none at all - and the fast paths below index
		// by NumChannels, so pad the shortfall with empty views rather than read off the end.
		ChannelViews.SetNum(NumChannels);

		// The fast paths below read a whole block from every channel, so anything the graph did not produce
		// goes the sparse route instead, where it expands to silence. The mixer cannot take an absence.
		if (Audio::ArrayCountEmptyChannels(ChannelViews) > 0)
		{
			Audio::ArraySparseInterleave(ChannelViews, NumFramesPerExecute, MakeArrayView(OutInterleaved, NumFramesPerExecute * NumChannels));
			return;
		}

		TArray<const float*, TInlineAllocator<Audio::MaxStackAudioBufferChannels>> ChannelPtrs;
		ChannelPtrs.Reserve(NumChannels);
		for (const TArrayView<const float>& ChannelView : ChannelViews)
		{
			ChannelPtrs.Add(ChannelView.GetData());
		}

		// Mono fast path: interleaving a single channel is a straight copy.
		if (NumChannels == 1)
		{
			FMemory::Memcpy(OutInterleaved, ChannelPtrs[0], NumFramesPerExecute * sizeof(float));
			return;
		}

		// Stereo fast path: SIMD interleave (ISPC / VectorShuffle) from SignalProcessing. Handles any
		// frame count, so no block-size guard is needed here.
		if (NumChannels == 2)
		{
			Audio::ArrayInterleave2Channel(
				TArrayView<const float>(ChannelPtrs[0], NumFramesPerExecute),
				TArrayView<const float>(ChannelPtrs[1], NumFramesPerExecute),
				TArrayView<float>(OutInterleaved, 2 * NumFramesPerExecute));
			return;
		}

		// General multi-channel fallback (3+ channels): ArrayInterleave iterates frame-first so the
		// interleaved output is written contiguously (each output cache line written once). There is
		// no channel-count-specialized SIMD interleave beyond stereo.
		Audio::ArrayInterleave(ChannelPtrs.GetData(), OutInterleaved, NumFramesPerExecute, NumChannels);
	}

	void FMetasoundGenerator::ApplyPendingUpdatesToInputs()
	{
		using namespace Frontend;
		using namespace MetasoundGeneratorPrivate;

		auto ProcessPack = [&](FMetasoundParameterPackStorage* Pack)
			{
				for (auto Walker = Pack->begin(); Walker != Pack->end(); ++Walker)
				{
					if (const FParameterPackSetter* ParameterPackSetter = ParameterPackSetters.Find(Walker->Name))
					{
						if (ParameterPackSetter->DataType == Walker->TypeName)
						{
							ParameterPackSetter->SetParameterWithPayload(Walker->GetPayload());
						}
					}
				}
			};

		auto DrainParameterQueue = [this]()
			{
				TOptional<FMetaSoundParameterTransmitter::FParameter> Parameter;
				while ((Parameter = ParameterChannel->GetQueue().Dequeue()))
				{
					if (FParameterSetter* Setter = ParameterSetters.Find(Parameter->Name))
					{
						Setter->Assign(OperatorSettings, Parameter->Value, Setter->DataReference);
					}
				}
			};

		// Handle parameters from the FMetasoundParameterTransmitter
		if (ParameterChannel.IsValid())
		{
			FParameterQueueGate& Gate = ParameterChannel->GetGate();
			if (!bUseParameterGate)
			{
				DrainParameterQueue();
			}
			else if (Gate.TryEnter())
			{
				ON_SCOPE_EXIT
				{
					Gate.Exit();
				};

				DrainParameterQueue();
			}
			else if (Gate.TryClaimContentionReport())
			{
				UE_LOGF(LogMetaSound, Warning,
					"MetaSound '%ls' skipped draining a parameter queue that another generator is draining (device %u, instance %llu).",
					*AssetPath.ToString(),
					Gate.GetDeviceID(),
					Gate.GetInstanceID());
			}
		}

		// Handle parameter packs that have come from the IAudioParameterInterface system...
		if (ParameterPackReceiver.IsValid())
		{
			FMetasoundParameterStorageWrapper Pack;
			while (ParameterPackReceiver->CanPop())
			{
				ParameterPackReceiver->Pop(Pack);
				ProcessPack(Pack.Get().Get());
			}
		}

		// Handle parameter packs that came from QueueParameterPack...
		TSharedPtr<FMetasoundParameterPackStorage> QueuedParameterPack;
		while (ParameterPackQueue.Dequeue(QueuedParameterPack))
		{
			ProcessPack(QueuedParameterPack.Get());
		}
	}

	void FMetasoundGenerator::HandleRenderTimingEnableDisable()
	{
		if (bDoRuntimeRenderTiming && !RenderTimer)
		{
			RenderTimer = MakeUnique<MetasoundGeneratorPrivate::FRenderTimer>(OperatorSettings, 1. /* AnalysisPeriod */);
		}
		else if (!bDoRuntimeRenderTiming && RenderTimer)
		{
			RenderTimer = nullptr;
			RenderTime = 0.0;
		}
	}

	FMetasoundConstGraphGenerator::FMetasoundConstGraphGenerator(FGeneratorInitParams&& InInitParams)
	: FMetasoundGenerator(InInitParams.OperatorSettings)
	{
		Init(MoveTemp(InInitParams));
	}

	FMetasoundConstGraphGenerator::FMetasoundConstGraphGenerator(const FOperatorSettings& InOperatorSettings)
	: FMetasoundGenerator(InOperatorSettings)
	{
	}

	static FThreadSafeCounter NumActiveConstGraphs;
	void FMetasoundConstGraphGenerator::Init(FGeneratorInitParams&& InParams)
	{
		NumActiveConstGraphs.Increment();
		CSV_CUSTOM_STAT(Audio_Metasound, NumActiveConstGraphs, NumActiveConstGraphs.GetValue(), ECsvCustomStatOp::Set);

		InitBase(InParams);
		AudioDeviceID = InParams.AudioDeviceID;

		// attempt to use operator cache instead of building a new operator.
		bool bDidUseCachedOperator = false;

#if WITH_EDITOR

		// Do not enable the automatic operator pool if the editor is enabled because it 
		// will hold onto metasounds while they are being edited.  When the metasound
		// is played, it will retrieve the cached metasound instead of the latest. 
	 	const bool bIsOperatorPoolEnabled = false;

#else // !WITH_EDITOR
	  
		const bool bIsOperatorPoolEnabled = ConsoleVariables::bEnableExperimentalAutoCachingForOneShotOperators || ConsoleVariables::bEnableExperimentalAutoCachingForAllOperators;
		// Dynamic operators cannot use the operator cache because they can change their internal structure. 
		// The operator cache assumes that the operator is unchanged from it's original structure. 
		if (bIsOperatorPoolEnabled)
		{
			bUseOperatorPool = ConsoleVariables::bEnableExperimentalAutoCachingForAllOperators || MetasoundGeneratorPrivate::HasOneShotInterface(InParams.Graph->GetVertexInterface());
		}

#endif // if WITH_EDITOR

		// check the cache for manually pre-cached operators
		// even if the cvars disable automatic cache population.
		bDidUseCachedOperator = TryUseCachedOperator(InParams, true /* bTriggerGenerator */);

		if (!bDidUseCachedOperator)
		{
			if (bUseOperatorPool)
			{
				// Kept for the Reset when the operator is released to the pool
				EnvironmentPtr = MakeUnique<FMetasoundEnvironment>(InParams.Environment);
			}

			GraphRenderCost = FGraphRenderCost::MakeGraphRenderCost();
			InParams.GraphRenderCost = GraphRenderCost;
			BuildGraph(MoveTemp(InParams));
		}
	}

	FMetasoundConstGraphGenerator::~FMetasoundConstGraphGenerator()
	{
		NumActiveConstGraphs.Decrement();
		CSV_CUSTOM_STAT(Audio_Metasound, NumActiveConstGraphs, NumActiveConstGraphs.GetValue(), ECsvCustomStatOp::Set);

		if (BuilderTask.IsValid())
		{
			BuilderTask->EnsureCompletion();
			BuilderTask = nullptr;
		}

		if (bUseOperatorPool)
		{
			UpdateGraphIfPending();
			ReleaseOperatorToCache();
		}
	}

	bool FMetasoundConstGraphGenerator::TryUseCachedOperator(FGeneratorInitParams& InInitParams, bool bInTriggerGraph)
	{
		using namespace MetasoundGeneratorPrivate;
		METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE(FMetasoundConstGraphGenerator::TryUseCachedOperator);

		FMetasoundGeneratorModule& Module = FModuleManager::GetModuleChecked<FMetasoundGeneratorModule>("MetasoundGenerator");
		if (const TSharedPtr<FOperatorPool> Pool = Module.GetOperatorPool(AudioDeviceID))
		{
			// See if the cache has an operator with matching OperatorID
			const FOperatorContext Context = FOperatorContext::FromInitParams(InInitParams);
			OperatorPoolInstanceInfo = FOperatorPoolInstanceInfo{ FOperatorPoolEntryID{InInitParams.Graph->GetInstanceID(), InInitParams.OperatorSettings}, FOperatorPool::GetGeneration(), Context.GraphAssetPath, false, InInitParams.Graph };
			FOperatorAndInputs GraphOperatorAndInputs = Pool->ClaimOperator(*OperatorPoolInstanceInfo, Context);
			if (GraphOperatorAndInputs.Operator.IsValid())
			{
				UE_LOGF(LogMetasoundGenerator, VeryVerbose, "Using cached operator %ls for MetaSound %ls", *OperatorPoolInstanceInfo->EntryID.ToString(), *InInitParams.AssetPath.ToString());
				bUseOperatorPool = true; // raise this flag to make sure we put the operator back in the pool (regardless of CVAR state)

				// Apply and default inputs to the operator.
				GeneratorBuilder::ResetGraphOperatorInputs(OperatorSettings, MoveTemp(InInitParams.DefaultParameters), GraphOperatorAndInputs.Inputs);

				GraphRenderCost = GraphOperatorAndInputs.RenderCost;
				if (!GraphRenderCost)
				{
					GraphRenderCost = FGraphRenderCost::MakeGraphRenderCost();
				}
				
				InInitParams.GraphRenderCost = GraphRenderCost;

				// Reset operator internal state before playing it.
				if (IOperator::FResetFunction Reset = GraphOperatorAndInputs.Operator->GetResetFunction())
				{
					EnvironmentPtr = MakeUnique<FMetasoundEnvironment>(InInitParams.Environment);
					IOperator::FResetParams ResetParams {OperatorSettings, *EnvironmentPtr, GraphRenderCost.Get()};
					Reset(GraphOperatorAndInputs.Operator.Get(), ResetParams);
				}
				
				// Create data needed for MetaSound Generator
				FMetasoundGeneratorData Data = GeneratorBuilder::BuildGeneratorData(OperatorSettings, InInitParams, MoveTemp(GraphOperatorAndInputs), nullptr);

				SetGraph(MakeUnique<FMetasoundGeneratorData>(MoveTemp(Data)), bInTriggerGraph);
				
				return true;
			}
		}

		return false;
	}

	void FMetasoundConstGraphGenerator::ReleaseOperatorToCache()
	{
		using namespace MetasoundGeneratorPrivate;
		METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE(FMetasoundConstGraphGenerator::ReleaseOperatorToCache);

		if (OperatorPoolInstanceInfo.IsSet())
		{
			TUniquePtr<IOperator> GraphOperator = ReleaseGraphOperator();
			FInputVertexInterfaceData InputData = ReleaseInputVertexData();
			FMetasoundGeneratorModule& Module = FModuleManager::GetModuleChecked<FMetasoundGeneratorModule>("MetasoundGenerator");
			const TSharedPtr<FOperatorPool> Pool = Module.GetOperatorPool(AudioDeviceID);

			if (Pool.IsValid() && GraphOperator.IsValid())
			{
				// Release graph operator and input data to the cache
				UE_LOGF(LogMetasoundGenerator, VeryVerbose, "Caching operator %ls", *OperatorPoolInstanceInfo->EntryID.ToString());

				// Hand back the consumer SetGraph added. Outside the EnvironmentPtr guard below, so an
				// operator cached without one still leaves its counts as the builder set them.
				BufferTableAdjustGraphOutputConsumers(-1);

				// give the operator a chance to reduce its memory footprint before being cached
				// in the future this should be a conanical phase of an operator's lifecycle (i.e. Reset, Execute, Hybernate)
				if (EnvironmentPtr.IsValid())
				{
					if (IOperator::FResetFunction Reset = GraphOperator->GetResetFunction())
					{
						// No table on the way into the cache - this operator is about to outlive the graph
						// that owns one.
						FOperatorSettings HibernateSettings = OperatorSettings;
						HibernateSettings.SetAudioBufferTable(nullptr);

						IOperator::FResetParams ResetParams {HibernateSettings, *EnvironmentPtr.Get()};
						Reset(GraphOperator.Get(), ResetParams);
					}
				}

				// Clear out any internal references to graph data before adding to
				// operator pool. MetaSound data references are not thread safe which
				// requires that data references be removed before transferring 
				// data references to the operator pool. The operator pool is accessed
				// from multiple threads and so failure to remove internal data
				// references may result in a race condition on deallocating references.
				ClearGraph();

				FOperatorAndInputs OperatorAndInputs{ MoveTemp(GraphOperator), MoveTemp(InputData), MoveTemp(GraphRenderCost) };
				Pool->ReturnOperator(*OperatorPoolInstanceInfo, MoveTemp(OperatorAndInputs));
			}
			else if (Pool.IsValid())
			{
				Pool->ReleaseClaim(*OperatorPoolInstanceInfo);
			}

			OperatorPoolInstanceInfo->bClaimed = false;
		}
	}

	void FMetasoundConstGraphGenerator::BuildGraph(FGeneratorInitParams&& InInitParams)
	{
		const bool bBuildAsync = !InInitParams.bBuildSynchronous && Metasound::ConsoleVariables::bEnableAsyncMetaSoundGeneratorBuilder;

		BuilderTask = MakeUnique<FAsyncTask<FAsyncMetaSoundBuilder>>(this, MoveTemp(InInitParams), true /* bTriggerGenerator */);
		
		if (bBuildAsync)
		{
			// Build operator asynchronously
			BuilderTask->StartBackgroundTask(GBackgroundPriorityThreadPool);
		}
		else
		{
			// Build operator synchronously
			BuilderTask->StartSynchronousTask();
			BuilderTask = nullptr;
			UpdateGraphIfPending();
		}
	}

	FMetasoundDynamicGraphGenerator::FMetasoundDynamicGraphGenerator(const FOperatorSettings& InOperatorSettings)
	: FMetasoundGenerator(InOperatorSettings)
	{
		// Leased before Init so the transactor's queue can be made from these settings. Nodes added to the live
		// graph are built from the queue's settings, and CAT ones need the table.
		OperatorSettings.SetAudioBufferTable(GetOrCreateBufferTable(OperatorSettings, NAME_None));
	}

	static FThreadSafeCounter NumActiveDynamicGraphs;
	FMetasoundDynamicGraphGenerator::~FMetasoundDynamicGraphGenerator()
	{
		NumActiveDynamicGraphs.Decrement();
		CSV_CUSTOM_STAT(Audio_Metasound, NumActiveDynamicGraphs, NumActiveDynamicGraphs.GetValue(), ECsvCustomStatOp::Set);

		if (BuilderTask.IsValid())
		{
			BuilderTask->EnsureCompletion();
			BuilderTask = nullptr;
		}
	}
	
	void FMetasoundDynamicGraphGenerator::Init(FMetasoundDynamicGraphGeneratorInitParams&& InParams)
	{
		NumActiveDynamicGraphs.Increment();
		CSV_CUSTOM_STAT(Audio_Metasound, NumActiveDynamicGraphs, NumActiveDynamicGraphs.GetValue(), ECsvCustomStatOp::Set);

		InitBase(InParams);
		AudioOutputNames = InParams.AudioOutputNames;
		BuildGraph(MoveTemp(InParams));
	}

	void FMetasoundDynamicGraphGenerator::BuildGraph(FMetasoundDynamicGraphGeneratorInitParams&& InParams)
	{
		const bool bBuildAsync = !InParams.bBuildSynchronous && Metasound::ConsoleVariables::bEnableAsyncMetaSoundGeneratorBuilder;

		BuilderTask = MakeUnique<FAsyncTask<FAsyncDynamicMetaSoundBuilder>>(this, MoveTemp(InParams), true /* bTriggerGenerator */);

		if (bBuildAsync)
		{
			// Build operator asynchronously
			BuilderTask->StartBackgroundTask(GBackgroundPriorityThreadPool);
		}
		else
		{
			// Build operator synchronously
			BuilderTask->StartSynchronousTask();
			BuilderTask = nullptr;
			UpdateGraphIfPending();
		}
	}

	void FMetasoundDynamicGraphGenerator::OnInputAdded(const FVertexName& InVertexName, const FInputVertexInterfaceData& InGraphInputs)
	{
		// Update vertex data and set parameters. 
		VertexInterfaceData.GetInputs() = InGraphInputs;
		GeneratorBuilder::AddParameterSetterIfWritable(InVertexName, VertexInterfaceData.GetInputs(), ParameterSetters, ParameterPackSetters);

		VertexInterfaceChangesSinceLastBroadcast.Add({ InVertexName, EMetasoundFrontendClassType::Input, EVertexInterfaceChangeType::Added });
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		bVertexInterfaceHasChanged.store(true);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	void FMetasoundDynamicGraphGenerator::OnInputRemoved(const FVertexName& InVertexName, const FInputVertexInterfaceData& InGraphInputs)
	{
		VertexInterfaceData.GetInputs() = InGraphInputs;
		ParameterSetters.Remove(InVertexName);
		ParameterPackSetters.Remove(InVertexName);
		VertexInterfaceChangesSinceLastBroadcast.Add({ InVertexName, EMetasoundFrontendClassType::Input, EVertexInterfaceChangeType::Removed });
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		bVertexInterfaceHasChanged.store(true);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	void FMetasoundDynamicGraphGenerator::OnOutputAdded(const FVertexName& InVertexName, const FOutputVertexInterfaceData& InGraphOutputs)
	{
		MetasoundGeneratorPrivate::LogErrorIfIsAudioVertex(InVertexName, TEXT("The MetaSound Generator cannot dynamically add audio outputs"));
		const TArray<FAnyDataReference> PreviousOutputs = BufferTableGatherRetainedGraphOutputs();
		VertexInterfaceData.GetOutputs() = InGraphOutputs;
		BufferTableUpdateRetainedGraphOutputs(PreviousOutputs);

		if (Frontend::SourceOneShotInterface::Outputs::OnFinished == InVertexName)
		{
			OnFinishedTriggerRef = InGraphOutputs.GetDataReadReference<FTrigger>(InVertexName);
		}
		
		VertexInterfaceChangesSinceLastBroadcast.Add({ InVertexName, EMetasoundFrontendClassType::Output, EVertexInterfaceChangeType::Added });
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		bVertexInterfaceHasChanged.store(true);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	void FMetasoundDynamicGraphGenerator::OnOutputUpdated(const FVertexName& InVertexName, const FOutputVertexInterfaceData& InGraphOutputs)
	{
		const TArray<FAnyDataReference> PreviousOutputs = BufferTableGatherRetainedGraphOutputs();
		VertexInterfaceData.GetOutputs() = InGraphOutputs;
		BufferTableUpdateRetainedGraphOutputs(PreviousOutputs);

		// If it's an output audio buffer, update the internal reference	
		int32 AudioOutputIndex = AudioOutputNames.IndexOfByKey(InVertexName);
		if (INDEX_NONE != AudioOutputIndex)
		{
			// For CAT sources, the audio output vertex carries FChannelAgnosticType instead of
			// FAudioBuffer. GraphOutputAudio is empty in the CAT path, so update GraphCatOutput
			// instead. MixerOutput buffer and Transcoder are format-dependent (not reference-
			// dependent) and remain valid across reference updates.
			if (GraphCatOutput.IsSet())
			{
				GraphCatOutput->GraphOutput = InGraphOutputs.GetDataReadReference<FChannelAgnosticType>(InVertexName);
			}
			else
			{
				GraphOutputAudio[AudioOutputIndex] = InGraphOutputs.GetDataReadReference<FAudioBuffer>(InVertexName);
			}
		}
		// If it's the on-finished trigger, update the internal reference
		else if (Frontend::SourceOneShotInterface::Outputs::OnFinished == InVertexName)
		{
			OnFinishedTriggerRef = InGraphOutputs.GetDataReadReference<FTrigger>(InVertexName);
		}
		
		VertexInterfaceChangesSinceLastBroadcast.Add({ InVertexName, EMetasoundFrontendClassType::Output, EVertexInterfaceChangeType::Updated });
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		bVertexInterfaceHasChanged.store(true);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	void FMetasoundDynamicGraphGenerator::OnOutputRemoved(const FVertexName& InVertexName, const FOutputVertexInterfaceData& InGraphOutputs)
	{
		MetasoundGeneratorPrivate::LogErrorIfIsAudioVertex(InVertexName, TEXT("The MetaSound Generator cannot dynamically remove audio outputs"));

		const TArray<FAnyDataReference> PreviousOutputs = BufferTableGatherRetainedGraphOutputs();
		VertexInterfaceData.GetOutputs() = InGraphOutputs;
		BufferTableUpdateRetainedGraphOutputs(PreviousOutputs);
		VertexInterfaceChangesSinceLastBroadcast.Add({ InVertexName, EMetasoundFrontendClassType::Output, EVertexInterfaceChangeType::Removed });
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		bVertexInterfaceHasChanged.store(true);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	TUniquePtr<IOperator> FMetasoundDynamicGraphGenerator::ReleaseGraphOperator()
	{
		FMetasoundGenerator::ReleaseGraphOperator();

		// Never allow the dynamic operator to leave this object because it contains 
		// callbacks pointing to this object instance. If the dynamic operator left
		// this object, it could attempt to execute member functions on this object
		// after this object has been destroyed. (X╭╮X) 
		return nullptr;
	}

} 
