// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundCatWavePlayerNode.h"

#include "ChannelAgnostic/ChannelAgnosticTranscoding.h"
#include "ChannelAgnostic/ChannelAgnosticTypeUtils.h"
#include "DSP/FloatArrayMath.h"
#include "DSP/MultichannelBuffer.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "Internationalization/Text.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundBuildError.h"
#include "MetasoundBuilderInterface.h"
#include "MetasoundCatWavePlayerFormat.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundRenderCost.h"
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundTrace.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertex.h"
#include "MetasoundWave.h"
#include "Sound/SoundWaveProxyPlayer.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "TypeFamily/ChannelTypeFamily.h"

/**
 * Ported from MetasoundEngine/Private/MetasoundWavePlayerNode.cpp. What CAT changes:
 *
 * - One polymorphic FChannelAgnosticType output pin instead of N FAudioBuffer pins, so one configured
 *   node replaces the five channel variants.
 * - Format resolution, which production has no equivalent of: SelectFormatName and the
 *   Source/Auto/Custom chooser pick a format, CreateOutputCatOrLogFailure validates it.
 * - Transcoding. Production renders the player straight into its output buffers; this renders into a
 *   source-layout scratch and transcodes. RebuildTranscoder, RenderThroughTranscoder, SourceLayout.
 * - Re-pointing the player. Production sets the player's channel count once, from its pin count; here
 *   the output says nothing about the source's, so ConfigurePlayerFor follows each wave. Called from
 *   StartPlaying and from Execute's hot-reload block.
 * - Registration via TNodeFacade and one configuration, not a factory plus five variant structs.
 * - Its own MaxDecodeSizeInFrames CVar, so the two players tune independently.
 *
 * The rest is production's logic. Note it was restyled on the way over - ExecuteSubblocks in
 * particular - so diffing the two files shows formatting noise alongside the real differences.
 */

#define LOCTEXT_NAMESPACE "MetasoundExperimentalNodes_CatWavePlayer"

DEFINE_LOG_CATEGORY_STATIC(LogCatWavePlayer, Log, All);

namespace Metasound::CatWavePlayer
{
	METASOUND_PARAM(InputTriggerPlay,       "Play",                "Play the wave player.");
	METASOUND_PARAM(InputTriggerStop,       "Stop",                "Stop the wave player.");
	METASOUND_PARAM(InputWaveAsset,         "Wave Asset",          "The wave asset to be real-time decoded.");
	METASOUND_PARAM(InputStartTime,         "Start Time",          "Time into the wave asset to start (seek) the wave asset.");
	METASOUND_PARAM(InputPitchShift,        "Pitch Shift",         "The pitch shift to use for the wave asset in semitones.");
	METASOUND_PARAM(InputLoop,              "Loop",                "Whether or not to loop between the start and specified end times.");
	METASOUND_PARAM(InputLoopStart,         "Loop Start",          "When to start the loop.");
	METASOUND_PARAM(InputLoopDuration,      "Loop Duration",       "The duration of the loop when wave player is enabled for looping. A negative value will loop the whole wave asset.");
	METASOUND_PARAM(InputMaintainAudioSync, "Maintain Audio Sync", "Force audio to seek to maintain sample accurate playback even if the source audio is latent");

	METASOUND_PARAM(OutputTriggerOnPlay,       "On Play",            "Triggers when Play is triggered.");
	METASOUND_PARAM(OutputTriggerOnDone,       "On Finished",        "Triggers when the wave played has finished playing or Stop is triggered.");
	METASOUND_PARAM(OutputTriggerOnNearlyDone, "On Nearly Finished", "Triggers when the wave played has almost finished playing (the block before it finishes). Allows time for logic to trigger different variations to play seamlessly.");
	METASOUND_PARAM(OutputTriggerOnLooped,     "On Looped",          "Triggers when the wave player has looped.");
	METASOUND_PARAM(OutputTriggerOnCuePoint,   "On Cue Point",       "Triggers when a wave cue point was hit during playback.");
	METASOUND_PARAM(OutputCuePointID,          "Cue Point ID",       "The cue point ID that was triggered.");
	METASOUND_PARAM(OutputCuePointLabel,       "Cue Point Label",    "The cue point label that was triggered (if there was a label parsed in the imported .wav file).");
	METASOUND_PARAM(OutputLoopRatio,           "Loop Percent",       "Returns the current playback location as a ratio of the loop (0-1) if looping is enabled.");
	METASOUND_PARAM(OutputPlaybackLocation,    "Playback Location",  "Returns the absolute position of the wave playback as a ratio of wave duration (0-1).");
	METASOUND_PARAM(OutputPlaybackTime,        "Playback Time",      "Returns the current absolute playback time of the wave.");
	METASOUND_PARAM(OutputIsPlayingAudio,      "Is Playing Audio",   "True while the wave is producing decoded, non-silent audio (after the initial decode stall, until finished).");
	METASOUND_PARAM(OutputAudio,               "Audio Out",          "Channel-agnostic audio output. The wave is up or down mixed to the resolved format.");

	// Separate from au.MetaSound.WavePlayer.MaxDecodeSizeInFrames so the two players tune
	// independently; same default.
	static int32 MaxDecodeSizeInFrames = 1024;
	FAutoConsoleVariableRef CVarCatWavePlayerMaxDecodeSizeInFrames(
		TEXT("au.MetaSound.CatWavePlayer.MaxDecodeSizeInFrames"),
		MaxDecodeSizeInFrames,
		TEXT("Max size in frames used for decoding audio in the channel-agnostic MetaSound wave player node.\n")
		TEXT("Default: 1024"),
		ECVF_Default);

	static const FName FormatNotSupportedErrorType = "CatWavePlayerFormatNotSupported";

	// Taken from the node configuration so a bare node and a configured one agree on the custom format.
	static FName GetDefaultCustomFormat()
	{
		static const FName DefaultCustomFormat = FMetasoundCatWavePlayerNodeConfiguration().CustomFormat;
		return DefaultCustomFormat;
	}

	class FCatWavePlayerOperatorData final : public TOperatorData<FCatWavePlayerOperatorData>
	{
	public:
		static const FLazyName OperatorDataTypeName;

		FCatWavePlayerOperatorData() = default;

		EMetasoundChannelAgnosticNodeFormatChooser Format = EMetasoundChannelAgnosticNodeFormatChooser::Source;
		FName CustomFormat = GetDefaultCustomFormat();
	};
	const FLazyName FCatWavePlayerOperatorData::OperatorDataTypeName = "FCatWavePlayerOperatorData";

	static FVertexInterface GetVertexInterface()
	{
		// Uncommon pins go to the Advanced view to keep the node small, matching production.
		FDataVertexMetadata InputLoopStartMetaData = METASOUND_GET_PARAM_METADATA(InputLoopStart);
		InputLoopStartMetaData.bIsAdvancedDisplay = true;

		FDataVertexMetadata InputLoopDurationMetaData = METASOUND_GET_PARAM_METADATA(InputLoopDuration);
		InputLoopDurationMetaData.bIsAdvancedDisplay = true;

		FDataVertexMetadata InputMaintainAudioSyncMetaData = METASOUND_GET_PARAM_METADATA(InputMaintainAudioSync);
		InputMaintainAudioSyncMetaData.bIsAdvancedDisplay = true;

		FDataVertexMetadata OutputTriggerOnNearlyDoneMetaData = METASOUND_GET_PARAM_METADATA(OutputTriggerOnNearlyDone);
		OutputTriggerOnNearlyDoneMetaData.bIsAdvancedDisplay = true;

		FDataVertexMetadata OutputTriggerOnCuePointMetaData = METASOUND_GET_PARAM_METADATA(OutputTriggerOnCuePoint);
		OutputTriggerOnCuePointMetaData.bIsAdvancedDisplay = true;

		FDataVertexMetadata OutputCuePointIDMetaData = METASOUND_GET_PARAM_METADATA(OutputCuePointID);
		OutputCuePointIDMetaData.bIsAdvancedDisplay = true;

		FDataVertexMetadata OutputCuePointLabelMetaData = METASOUND_GET_PARAM_METADATA(OutputCuePointLabel);
		OutputCuePointLabelMetaData.bIsAdvancedDisplay = true;

		FDataVertexMetadata OutputPlaybackLocationMetaData = METASOUND_GET_PARAM_METADATA(OutputPlaybackLocation);
		OutputPlaybackLocationMetaData.bIsAdvancedDisplay = true;

		// Display name deliberately differs from the pin name, as in production.
		FDataVertexMetadata OutputLoopRatioMetadata
		{
			METASOUND_GET_PARAM_TT(OutputLoopRatio),
			METASOUND_LOCTEXT("CatWavePlayer_LoopRatioDisplayName", "Loop Ratio"),
			true
		};

		return FVertexInterface(
			FInputVertexInterface(
				TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputTriggerPlay)),
				TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputTriggerStop)),
				TInputDataVertex<FWaveAsset>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputWaveAsset)),
				TInputDataVertex<FTime>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputStartTime), 0.0f),
				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputPitchShift), 0.0f),
				TInputDataVertex<bool>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputLoop), false),
				TInputDataVertex<FTime>(METASOUND_GET_PARAM_NAME(InputLoopStart), InputLoopStartMetaData, 0.0f),
				TInputDataVertex<FTime>(METASOUND_GET_PARAM_NAME(InputLoopDuration), InputLoopDurationMetaData, -1.0f),
				TInputConstructorVertex<bool>(METASOUND_GET_PARAM_NAME(InputMaintainAudioSync), InputMaintainAudioSyncMetaData, false)
			),
			FOutputVertexInterface(
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputTriggerOnPlay)),
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputTriggerOnDone)),
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME(OutputTriggerOnNearlyDone), OutputTriggerOnNearlyDoneMetaData),
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputTriggerOnLooped)),
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME(OutputTriggerOnCuePoint), OutputTriggerOnCuePointMetaData),
				TOutputDataVertex<int32>(METASOUND_GET_PARAM_NAME(OutputCuePointID), OutputCuePointIDMetaData),
				TOutputDataVertex<FString>(METASOUND_GET_PARAM_NAME(OutputCuePointLabel), OutputCuePointLabelMetaData),
				TOutputDataVertex<float>(METASOUND_GET_PARAM_NAME(OutputLoopRatio), OutputLoopRatioMetadata),
				TOutputDataVertex<float>(METASOUND_GET_PARAM_NAME(OutputPlaybackLocation), OutputPlaybackLocationMetaData),
				TOutputDataVertex<FTime>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputPlaybackTime)),
				TOutputDataVertex<bool>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputIsPlayingAudio)),
				TOutputDataVertex<FChannelAgnosticType>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputAudio))
			)
		);
	}

	FName SelectFormatName(
		const EMetasoundChannelAgnosticNodeFormatChooser InChooser,
		const FName InCustomFormat,
		const int32 InWaveNumChannels,
		const FName InSourceFormatName)
	{
		switch (InChooser)
		{
		case EMetasoundChannelAgnosticNodeFormatChooser::Custom:
			UE_LOGF(LogCatWavePlayer, Verbose, "Custom format '%ls'", *InCustomFormat.ToString());
			return InCustomFormat;

		case EMetasoundChannelAgnosticNodeFormatChooser::Auto:
		{
			// Auto locks the output to the bound wave's layout at build time, so a wave that only
			// arrives at runtime has nothing to derive from. Take the default rather than read
			// anything into a count of zero.
			if (InWaveNumChannels <= 0)
			{
				const FName DefaultFormat = FChannelAgnosticType::GetCatDefaultCatFormat();
				UE_LOGF(LogCatWavePlayer, Verbose, "Auto format '%ls'; no wave bound to derive one from",
					*DefaultFormat.ToString());
				return DefaultFormat;
			}

			// The wave's own layout, exactly - no widening, no clamping. Uncapped on the output side, so a
			// wave whose layout CAT can express but the mixer cannot yet play still resolves faithfully.
			// A channel count no layout describes yields None, which the caller turns into a build error.
			const TSharedPtr<const Audio::FDiscreteChannelTypeFamily> Layout =
				Audio::FChannelAgnosticUtils::FindDiscreteFormatFromNumChannels(InWaveNumChannels);
			const FName AutoFormat = Layout.IsValid() ? Layout->GetName() : NAME_None;
			UE_LOGF(LogCatWavePlayer, Verbose, "Auto format '%ls' from a %d channel wave",
				*AutoFormat.ToString(), InWaveNumChannels);
			return AutoFormat;
		}

		case EMetasoundChannelAgnosticNodeFormatChooser::Source:
		default:
		{
			const FName SourceFormat = InSourceFormatName != NAME_None
				? InSourceFormatName
				: FChannelAgnosticType::GetCatDefaultCatFormat();
			UE_LOGF(LogCatWavePlayer, Verbose, "Source format '%ls' (environment format %ls)",
				*SourceFormat.ToString(), InSourceFormatName != NAME_None ? *InSourceFormatName.ToString() : TEXT("unset"));
			return SourceFormat;
		}
		}
	}

	// CreateNew asserts on an abstract or unknown format; this falls back with a build error.
	static TOptional<FChannelAgnosticTypeWriteRef> CreateOutputCatOrLogFailure(
		const FName InRequestedFormat,
		const FOperatorSettings& InSettings,
		FBuildResults* OutResults)
	{
		// No clamp on output format channel counts. MaxDecoderChannels bounds what can be DECODED;
		// CAT is built to express formats far wider than the current mixer can play, and this node
		// should be able to output anything CAT defines.
		if (const Audio::FChannelTypeFamily* Format = FChannelAgnosticType::FindConcreteFormat(InRequestedFormat))
		{
			return FChannelAgnosticTypeWriteRef::CreateNew(InSettings, Format->GetName());
		}

		const FName DefaultFormat = FChannelAgnosticType::GetCatDefaultCatFormat();
		UE_LOGF(LogCatWavePlayer, Warning, "Cannot use format '%ls'; falling back to '%ls'",
			*InRequestedFormat.ToString(), *DefaultFormat.ToString());

		if (OutResults)
		{
			AddBuildError<FBuildErrorBase>(
				OutResults->Errors,
				FormatNotSupportedErrorType,
				FText::Format(
					METASOUND_LOCTEXT("CatWavePlayer_FormatNotSupportedError",
						"Wave Player (CAT): format {0} cannot be used - it is unregistered, abstract, or has too many channels. Falling back to {1}."),
					FText::FromName(InRequestedFormat),
					FText::FromName(DefaultFormat)));
		}

		// Unreachable while the plugin is enabled, since it registers the default format.
		if (const Audio::FChannelTypeFamily* Format = FChannelAgnosticType::FindConcreteFormat(DefaultFormat))
		{
			return FChannelAgnosticTypeWriteRef::CreateNew(InSettings, Format->GetName());
		}

		return {};
	}

	struct FCatWavePlayerOpArgs
	{
		FOperatorSettings Settings;
		FChannelAgnosticTypeWriteRef OutputAudio;
		FTriggerReadRef PlayTrigger;
		FTriggerReadRef StopTrigger;
		FWaveAssetReadRef WaveAsset;
		FTimeReadRef StartTime;
		FFloatReadRef PitchShift;
		FBoolReadRef bLoop;
		FTimeReadRef LoopStartTime;
		FTimeReadRef LoopDuration;
		bool bMaintainAudioSync;
		FNodeRenderCost CostReporter;
	};

	class FCatWavePlayerOperator final : public TExecutableOperator<FCatWavePlayerOperator>
	{
	public:
		// Maximum absolute pitch shift in octaves.
		static constexpr float MaxAbsPitchShiftInOctaves = 6.0f;

		explicit FCatWavePlayerOperator(FCatWavePlayerOpArgs&& InArgs)
			: OperatorSettings(InArgs.Settings)
			, CostReporter(InArgs.CostReporter)
			, PlayTrigger(MoveTemp(InArgs.PlayTrigger))
			, StopTrigger(MoveTemp(InArgs.StopTrigger))
			, WaveAsset(MoveTemp(InArgs.WaveAsset))
			, StartTime(MoveTemp(InArgs.StartTime))
			, PitchShift(MoveTemp(InArgs.PitchShift))
			, bLoop(MoveTemp(InArgs.bLoop))
			, LoopStartTime(MoveTemp(InArgs.LoopStartTime))
			, LoopDuration(MoveTemp(InArgs.LoopDuration))
			, bMaintainAudioSync(InArgs.bMaintainAudioSync)
			, OutputAudio(MoveTemp(InArgs.OutputAudio))
			, TriggerOnDone(FTriggerWriteRef::CreateNew(InArgs.Settings))
			, TriggerOnNearlyDone(FTriggerWriteRef::CreateNew(InArgs.Settings))
			, TriggerOnLooped(FTriggerWriteRef::CreateNew(InArgs.Settings))
			, TriggerOnCuePoint(FTriggerWriteRef::CreateNew(InArgs.Settings))
			, CuePointID(FInt32WriteRef::CreateNew(0))
			, CuePointLabel(FStringWriteRef::CreateNew(TEXT("")))
			, LoopPercent(FFloatWriteRef::CreateNew(0.0f))
			, PlaybackLocation(FFloatWriteRef::CreateNew(0.0f))
			, PlaybackTime(FTimeWriteRef::CreateNew(0.0))
			, IsPlayingAudio(FBoolWriteRef::CreateNew(false))
			, SwitchScratch(InPlace, InArgs.Settings, OutputAudio->GetTypeName())
		{
			CreatePlaceholderPlayer();
		}

		virtual ~FCatWavePlayerOperator() override = default;

		static const FNodeClassMetadata& GetNodeInfo()
		{
			auto Create = []() -> FNodeClassMetadata
			{
				FNodeClassMetadata Metadata
				{
					FNodeClassName{ TEXT("Experimental"), TEXT("Wave Player"), TEXT("Audio") },
					1, 0,
					METASOUND_LOCTEXT("CatWavePlayerDisplayName", "Wave Player (CAT)"),
					METASOUND_LOCTEXT("CatWavePlayerDescription", "Plays a wave asset to a single channel-agnostic output. The wave is up or down mixed to the resolved format."),
					PluginAuthor,
					PluginNodeMissingPrompt,
					GetVertexInterface(),
					{ NodeCategories::Generators },
					{
						METASOUND_LOCTEXT("CatWavePlayerKeyword_Sound", "Sound"),
						METASOUND_LOCTEXT("CatWavePlayerKeyword_Cue", "Cue"),
						METASOUND_LOCTEXT("CatWavePlayerKeyword_CAT", "CAT")
					},
					FNodeDisplayStyle{}
				};
				EnumAddFlags(Metadata.AccessFlags, Metasound::ENodeClassAccessFlags::Experimental);
				return Metadata;
			};
			static const FNodeClassMetadata Metadata = Create();
			return Metadata;
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace Metasound::Frontend;

			const FInputVertexInterfaceData& Inputs = InParams.InputData;
			const FOperatorSettings& Settings = InParams.OperatorSettings;

			// Defaults apply when the graph stored a bare node with no configuration override.
			FCatWavePlayerOperatorData Config;
			if (const FCatWavePlayerOperatorData* Found =
				CastOperatorData<const FCatWavePlayerOperatorData>(InParams.Node.GetOperatorData().Get()))
			{
				Config = *Found;
			}

			// Bind the wave first: the Auto leg derives the output format from it.
			FWaveAssetReadRef WaveAsset =
				Inputs.GetOrCreateDefaultDataReadReference<FWaveAsset>(METASOUND_GET_PARAM_NAME(InputWaveAsset), Settings);

			const FName SourceFormatName = InParams.Environment.Contains<FName>(SourceInterface::Environment::SourceFormatName)
				? InParams.Environment.GetValue<FName>(SourceInterface::Environment::SourceFormatName)
				: NAME_None;

			int32 WaveNumChannels = 0;
			if (const TSharedPtr<const FSoundWaveProxy> Proxy = WaveAsset->GetWaveProxy())
			{
				WaveNumChannels = Proxy->GetSoundWaveDataRef()->GetNumChannels();
			}
			const FName RequestedFormat = SelectFormatName(Config.Format, Config.CustomFormat, WaveNumChannels, SourceFormatName);
			TOptional<FChannelAgnosticTypeWriteRef> Output = CreateOutputCatOrLogFailure(RequestedFormat, Settings, &OutResults);
			if (!Output.IsSet())
			{
				// Nothing sensible left to render into; the build error is already recorded.
				return nullptr;
			}

			FCatWavePlayerOpArgs Args
			{
				Settings,
				MoveTemp(*Output),
				Inputs.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputTriggerPlay), Settings),
				Inputs.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputTriggerStop), Settings),
				MoveTemp(WaveAsset),
				Inputs.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(InputStartTime), Settings),
				Inputs.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputPitchShift), Settings),
				Inputs.GetOrCreateDefaultDataReadReference<bool>(METASOUND_GET_PARAM_NAME(InputLoop), Settings),
				Inputs.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(InputLoopStart), Settings),
				Inputs.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(InputLoopDuration), Settings),
				Inputs.GetOrCreateDefaultValue<bool>(METASOUND_GET_PARAM_NAME(InputMaintainAudioSync), Settings),
				FNodeRenderCost(InParams.GraphRenderCost ?
					InParams.GraphRenderCost->AddNode(InParams.Node.GetInstanceID(), InParams.Environment) : FNodeRenderCost{})
			};

			return MakeUnique<FCatWavePlayerOperator>(MoveTemp(Args));
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputTriggerPlay), PlayTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputTriggerStop), StopTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputWaveAsset), WaveAsset);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputStartTime), StartTime);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputPitchShift), PitchShift);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputLoop), bLoop);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputLoopStart), LoopStartTime);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputLoopDuration), LoopDuration);
			InOutVertexData.SetValue(METASOUND_GET_PARAM_NAME(InputMaintainAudioSync), bMaintainAudioSync);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputTriggerOnPlay), PlayTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputTriggerOnDone), TriggerOnDone);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputTriggerOnNearlyDone), TriggerOnNearlyDone);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputTriggerOnLooped), TriggerOnLooped);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputTriggerOnCuePoint), TriggerOnCuePoint);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputCuePointID), CuePointID);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputCuePointLabel), CuePointLabel);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputLoopRatio), LoopPercent);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputPlaybackLocation), PlaybackLocation);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputPlaybackTime), PlaybackTime);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputIsPlayingAudio), IsPlayingAudio);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputAudio), OutputAudio);
		}

		void Execute()
		{
			METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE(Metasound::FCatWavePlayerOperator::Execute);

			TriggerOnDone->AdvanceBlock();
			TriggerOnNearlyDone->AdvanceBlock();
			TriggerOnCuePoint->AdvanceBlock();
			TriggerOnLooped->AdvanceBlock();

			bDidWaveRenderThisBlock = false;

#if UE_USOUNDWAVE_HOT_RELOADING_ENABLED
			// Mid-playback hot-reload: if the SoundWave data has been republished since
			// playback started, rebind to the new snapshot and seek back to where we were.
			if (bIsPlaying && WaveAsset->IsSoundWaveValid() && CurrentSoundWaveData.IsValid() && ProxyPlayer.IsValid() && !ProxyPlayer->IsFinished())
			{
				const TSharedPtr<const FSoundWaveProxy> Proxy = WaveAsset->GetWaveProxy();
				if (Proxy.IsValid() && !Proxy->IsLatestData(CurrentSoundWaveData.Get()))
				{
					const float ResumeTimeSeconds = ProxyPlayer->GetCurrentPlaybackTimeSeconds();
					const TSharedRef<const FSoundWaveData> NewData = Proxy->GetSoundWaveDataRef();
					// CAT: a republished wave may have a different channel count, which production never
					// has to handle because its player's is fixed.
					ConfigurePlayerFor(NewData->GetNumChannels());
					// Only commit the snapshot once SetSoundWave succeeds, so a failure can be
					// retried next tick rather than leaving a dead player rendering.
					if (ProxyPlayer->SetSoundWave(NewData))
					{
						CurrentSoundWaveData = NewData;
						ProxyPlayer->SeekToTime(ResumeTimeSeconds);
					}
					else
					{
						bIsPlaying = false;
					}
				}
			}
#endif // UE_USOUNDWAVE_HOT_RELOADING_ENABLED

			// A missing transcoder is a failure state, not a slow path: render silence rather than
			// audio in the wrong layout.
			if (ProxyPlayer.IsValid() && Transcoder && SourceScratch.IsSet())
			{
				ProxyPlayer->SetSpeed(CalculateSpeedFromPitchShift());
				ProxyPlayer->SetLoop(*bLoop, LoopStartTime->GetSeconds(), LoopDuration->GetSeconds());
				bInSubblocks = true;
				ExecuteSubblocks();
				bInSubblocks = false;

				// A rebuild partway through can leave no transcoder; what was flushed before it stands.
				if (Transcoder && SourceScratch.IsSet())
				{
					TranscodeScratchIntoOutput();
				}
				else if (!bFlushedThisBlock)
				{
					OutputAudio->Zero();
				}
				bFlushedThisBlock = false;

				*LoopPercent = ProxyPlayer->GetLoopProgress();
				*PlaybackLocation = ProxyPlayer->GetPlaybackProgress();
				*PlaybackTime = FTime::FromSeconds(ProxyPlayer->GetCurrentPlaybackTimeSeconds());
				*IsPlayingAudio = bIsPlaying && ProxyPlayer->HasGeneratedRealAudio() && !ProxyPlayer->IsFinished();
			}
			else
			{
				*LoopPercent = 0.0f;
				*PlaybackLocation = 0.0f;
				*PlaybackTime = FTime::FromSeconds(0.0f);
				*IsPlayingAudio = false;

				OutputAudio->Zero();
			}

			if (bDidWaveRenderThisBlock)
			{
				CostReporter.SetRenderCost(1.f);
			}
		}

		void Reset(const IOperator::FResetParams& InResetParams)
		{
			ensure(ProxyPlayer->GetOutputSampleRate() == InResetParams.OperatorSettings.GetSampleRate());
			// OutputAudio was sized for the block length at construction, so a longer block would
			// render past the end of it.
			ensure(OperatorSettings.GetNumFramesPerBlock() == InResetParams.OperatorSettings.GetNumFramesPerBlock());
			OperatorSettings = InResetParams.OperatorSettings;

			SourceScratch.Reset();
			SwitchScratch->SetAudioBufferTable(OperatorSettings.GetAudioBufferTable());
			bFlushedThisBlock = false;

			TriggerOnDone->Reset();
			TriggerOnNearlyDone->Reset();
			TriggerOnLooped->Reset();
			TriggerOnCuePoint->Reset();

			*CuePointID = 0;
			*CuePointLabel = TEXT("");
			*LoopPercent = 0.0f;
			*PlaybackLocation = 0.0f;
			*PlaybackTime = FTime(0.0);
			*IsPlayingAudio = false;
			OutputAudio->Zero();

			// Keeps the channel count the player was configured for; only the wave and playback state go.
			ProxyPlayer->Reset(MakePlayerSettings(ProxyPlayer->GetOutputNumChannels()));
			RebuildTranscoder();

			CurrentWaveAsset = FWaveAsset();
			CurrentSoundWaveData.Reset();
			bIsPlaying = false;
			bDidWaveRenderThisBlock = false;
		}

	private:

		FSoundWaveProxyPlayer::FSettings MakePlayerSettings(const int32 InSourceNumChannels) const
		{
			FSoundWaveProxyPlayer::FSettings PlayerSettings(OperatorSettings.GetSampleRate(), InSourceNumChannels);
			PlayerSettings.MaxDecodeSizeFrames = FMath::IsPowerOfTwo(MaxDecodeSizeInFrames) ?
				MaxDecodeSizeInFrames : FMath::RoundUpToPowerOfTwo(MaxDecodeSizeInFrames);
			PlayerSettings.bMaintainAudioSync = bMaintainAudioSync;
			return PlayerSettings;
		}

		/**
		 * One channel deliberately, never derived from the output: an ambisonic or otherwise exotic
		 * output says nothing about what a decoder will produce. Never rendered through - StartPlaying
		 * re-points the player at the wave's real channel count first.
		 */
		void CreatePlaceholderPlayer()
		{
			ConfigurePlayerFor(1);
		}

		/**
		 * Point the player at a source layout. Takes a channel count because that is all a wave reports
		 * today; when waves carry their own bitmask this takes that instead and nothing downstream changes.
		 * The player converts by count alone, so RebuildTranscoder handles the layout - two CAT formats can
		 * share a count and mean different speakers (Stereo2Dot1 versus Surround3Dot0).
		 */
		void ConfigurePlayerFor(const int32 InSourceNumChannels)
		{
			checkf(InSourceNumChannels >= 1 && InSourceNumChannels <= MaxDecoderChannels,
				TEXT("A %d channel source cannot be decoded (limit %d)"), InSourceNumChannels, MaxDecoderChannels);

			const TSharedPtr<const Audio::FDiscreteChannelTypeFamily> Layout =
				Audio::FChannelAgnosticUtils::FindDiscreteFormatFromNumChannels(InSourceNumChannels);
			if (Layout == SourceLayout && ProxyPlayer.IsValid())
			{
				return;
			}
			SourceLayout = Layout;

			// The count is passed rather than read back off SourceLayout: the player has to stay
			// constructible even where CAT cannot name the layout, which is any build without the
			// schemas loaded. Nothing transcodes there, but nothing crashes either.
			if (ProxyPlayer.IsValid())
			{
				// Drops any bound wave, so callers rebind afterwards.
				ProxyPlayer->Reset(MakePlayerSettings(InSourceNumChannels));
			}
			else
			{
				ProxyPlayer = FSoundWaveProxyPlayer::Create(MakePlayerSettings(InSourceNumChannels));
			}

			RebuildTranscoder();
		}

		void RebuildTranscoder()
		{
			// Partway through a block, send what the old layout already rendered before its scratch is replaced.
			if (bInSubblocks && Transcoder && SourceScratch.IsSet())
			{
				TranscodeScratchIntoOutput();
				SourceScratch->Zero();
				bFlushedThisBlock = true;
			}

			// SourceLayout is whatever ConfigurePlayerFor last pointed the player at. The output format is
			// fixed for the operator lifetime; only the source moves here, as the bound wave changes.
			const FName OutputFormatName = OutputAudio->GetType().GetName();
			const Audio::FChannelTypeFamily* ToType = Audio::GetChannelRegistry().FindConcreteChannel(OutputFormatName);

			// A resolved transcoder captures its speaker orders and gain matrix by value, so it stays
			// valid even if the registry is mutated mid-playback. A failure here can therefore only
			// affect the next rebuild, never audio already in flight.
			if (!ensureMsgf(SourceLayout.IsValid() && ToType,
				TEXT("Cannot transcode the source to '%s'"), *OutputFormatName.ToString()))
			{
				ClearTranscodeState();
				return;
			}

			// TranscodeMethod and MixMethod are fixed for now; they should come from page or platform
			// settings once there is somewhere to put them.
			Audio::ChannelAgnosticTranscoder::FTranscoder Resolved = Audio::FTranscoderResolver::Resolve(*SourceLayout,
				{
					.ToType = *ToType,
					.TranscodeMethod = Audio::EChannelTranscodeMethod::MixUpOrDown,
					.MixMethod = Audio::EChannelMapMonoUpmixMethod::FullVolume
				});

			// Resolve is not total - a discrete pair with no buildable gain matrix yields nothing.
			if (!ensureMsgf(static_cast<bool>(Resolved), TEXT("No transcoder from '%s' to '%s'"),
				*SourceLayout->GetName().ToString(), *OutputFormatName.ToString()))
			{
				ClearTranscodeState();
				return;
			}

			Transcoder = MoveTemp(Resolved);

			SourceScratch.Emplace(*SourceLayout, OperatorSettings.GetNumFramesPerBlock(), OperatorSettings.GetAudioBufferTable());

			UE_LOGF(LogCatWavePlayer, Verbose, "Transcoding '%ls' to '%ls'",
				*SourceLayout->GetName().ToString(), *OutputFormatName.ToString());
		}

		/**
		 * Renders silence until a later wave change resolves a transcoder. Passing the source through
		 * unconverted was rejected - mis-spatialised audio is harder to notice than silence.
		 */
		void ClearTranscodeState()
		{
			Transcoder = nullptr;
			// The player may already be configured for a different count, so it must not render into the old layout.
			SourceScratch.Reset();
		}

		// After a flush the output already holds the first part of the block. Transcodes are linear and the
		// scratch is silent before the switch, so adding the rest gives the whole block.
		void TranscodeScratchIntoOutput()
		{
			if (!bFlushedThisBlock)
			{
				Audio::FChannelAgnosticUtils::Transcode(Transcoder, *SourceScratch, *OutputAudio);
				return;
			}

			Audio::FChannelAgnosticUtils::Transcode(Transcoder, *SourceScratch, *SwitchScratch);
			for (int32 Channel = 0; Channel < SwitchScratch->NumChannels(); ++Channel)
			{
				const TArrayView<const float> Rest = SwitchScratch->GetChannel(Channel);
				if (!Rest.IsEmpty())
				{
					Audio::ArrayMixIn(Rest, OutputAudio->GetOrCreateChannel(Channel));
				}
			}
		}

		void RenderSegmentIntoScratch(const int32 StartFrame, const int32 NumFrames, TArray<FSoundWaveProxyPlayer::FSourceEvent>& OutSourceEvents)
		{
			if (!SourceScratch.IsSet())
			{
				return;
			}

			Audio::FMultichannelBufferView SegmentView;
			SegmentView.Reserve(SourceScratch->NumChannels());
			for (int32 Channel = 0; Channel < SourceScratch->NumChannels(); ++Channel)
			{
				SegmentView.Add(SourceScratch->GetOrCreateChannel(Channel).Slice(StartFrame, NumFrames));
			}

			ProxyPlayer->RenderMultiChannelAudio(StartFrame, SegmentView, OutSourceEvents);
		}

		void ExecuteSubblocks()
		{
			// Walk Play and Stop triggers, rendering the audio between them. Triggers can land
			// on frame 0, on the last frame, coincide, or produce zero-length segments, so the
			// frame bookkeeping here is deliberate.
			int32 PlayTrigIndex = 0;
			int32 NextPlayFrame = 0;
			const int32 NumPlayTrigs = PlayTrigger->NumTriggeredInBlock();

			int32 StopTrigIndex = 0;
			int32 NextStopFrame = 0;
			const int32 NumStopTrigs = StopTrigger->NumTriggeredInBlock();

			int32 CurrAudioFrame = 0;
			int32 NextAudioFrame = 0;
			const int32 LastAudioFrame = OperatorSettings.GetNumFramesPerBlock() - 1;
			const int32 NoTrigger = OperatorSettings.GetNumFramesPerBlock() << 1;

			while (NextAudioFrame < LastAudioFrame)
			{
				NextPlayFrame = (PlayTrigIndex < NumPlayTrigs) ? (*PlayTrigger)[PlayTrigIndex] : NoTrigger;
				NextStopFrame = (StopTrigIndex < NumStopTrigs) ? (*StopTrigger)[StopTrigIndex] : NoTrigger;

				NextAudioFrame = FMath::Min(NextPlayFrame, NextStopFrame);
				if (NextAudioFrame == NoTrigger)
				{
					NextAudioFrame = OperatorSettings.GetNumFramesPerBlock();
				}

				while (CurrAudioFrame != NextAudioFrame)
				{
					if (bIsPlaying)
					{
						RenderFrameRange(CurrAudioFrame, NextAudioFrame);
					}
					else
					{
						ZeroFrameRange(CurrAudioFrame, NextAudioFrame);
					}
					CurrAudioFrame = NextAudioFrame;
				}

				if (CurrAudioFrame == NextPlayFrame)
				{
					if (!StartPlaying())
					{
						TriggerOnDone->TriggerFrame(CurrAudioFrame);
					}
					++PlayTrigIndex;
				}

				if (CurrAudioFrame == NextStopFrame)
				{
					bIsPlaying = false;
					TriggerOnDone->TriggerFrame(CurrAudioFrame);
					++StopTrigIndex;
				}
			}
		}

		void RenderFrameRange(int32 StartFrame, int32 EndFrame)
		{
			METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE(Metasound::FCatWavePlayerOperator::RenderFrameRange);

			check(ProxyPlayer.IsValid());
			check(ProxyPlayer->IsPlayerValid());
			check(bIsPlaying);

			const int32 NumFramesToGenerate = EndFrame - StartFrame;
			bDidWaveRenderThisBlock = true;

			TArray<FSoundWaveProxyPlayer::FSourceEvent> SourceEvents;
			if (NumFramesToGenerate > 0)
			{
				RenderSegmentIntoScratch(StartFrame, NumFramesToGenerate, SourceEvents);
				bIsPlaying = !ProxyPlayer->IsFinished();
			}

			for (const FSoundWaveProxyPlayer::FSourceEvent& SourceEvent : SourceEvents)
			{
				switch (SourceEvent.Type)
				{
				case FSoundWaveProxyPlayer::FSourceEvent::Loop:
					TriggerOnLooped->TriggerFrame(SourceEvent.OutputFrameIndex);
					break;
				case FSoundWaveProxyPlayer::FSourceEvent::OnNearlyFinished:
					TriggerOnNearlyDone->TriggerFrame(SourceEvent.OutputFrameIndex);
					break;
				case FSoundWaveProxyPlayer::FSourceEvent::OnFinished:
					TriggerOnDone->TriggerFrame(SourceEvent.OutputFrameIndex);
					break;
				case FSoundWaveProxyPlayer::FSourceEvent::CuePoint:
				{
					check(ProxyPlayer->GetCuePoints().IsValidIndex(SourceEvent.CuePointIndex));
					const FSoundWaveCuePoint& CuePoint = ProxyPlayer->GetCuePoints()[SourceEvent.CuePointIndex];
					*CuePointID = CuePoint.CuePointID;
					*CuePointLabel = CuePoint.Label;
					TriggerOnCuePoint->TriggerFrame(SourceEvent.OutputFrameIndex);
				}
				break;
				}
			}
		}

		void ZeroFrameRange(const int32 StartFrame, const int32 EndFrame)
		{
			const int32 NumFramesToZero = EndFrame - StartFrame;

			// A whole idle block leaves the scratch absent, so the transcode writes no rows either.
			if (NumFramesToZero == OperatorSettings.GetNumFramesPerBlock())
			{
				return;
			}

			if (NumFramesToZero > 0 && SourceScratch.IsSet())
			{
				// Every channel, whatever they mean in this format - silence is silence.
				for (int32 Channel = 0; Channel < SourceScratch->NumChannels(); ++Channel)
				{
					const TArrayView<float> ChannelView = SourceScratch->GetOrCreateChannel(Channel);
					FMemory::Memset(ChannelView.GetData() + StartFrame, 0, NumFramesToZero * ChannelView.GetTypeSize());
				}
			}
		}

		float GetPitchShiftClamped() const
		{
			return FMath::Clamp(*PitchShift, -12.0f * MaxAbsPitchShiftInOctaves, 12.0f * MaxAbsPitchShiftInOctaves);
		}

		float CalculateSpeedFromPitchShift() const
		{
			return FMath::Pow(2.0f, GetPitchShiftClamped() / 12.0f);
		}

		bool StartPlaying()
		{
			check(ProxyPlayer.IsValid());
			CurrentWaveAsset = *WaveAsset;

			// Snapshot the wave data so the hot-reload check in Execute can spot a republish.
			const TSharedPtr<const FSoundWaveProxy> Proxy = CurrentWaveAsset.GetWaveProxy();
			if (!Proxy.IsValid())
			{
				bIsPlaying = false;
				return false;
			}

			const TSharedRef<const FSoundWaveData> NewSoundWaveData = Proxy->GetSoundWaveDataRef();

			// CAT: production has no equivalent, its player's channel count never moves. Must precede
			// SetSoundWave, as a change resets the player and drops the wave.
			ConfigurePlayerFor(NewSoundWaveData->GetNumChannels());

			CurrentSoundWaveData = NewSoundWaveData;
			if (ProxyPlayer->SetSoundWave(NewSoundWaveData))
			{
				ProxyPlayer->SetSpeed(CalculateSpeedFromPitchShift());
				ProxyPlayer->SetLoop(*bLoop, LoopStartTime->GetSeconds(), LoopDuration->GetSeconds());
				ProxyPlayer->SeekToTime(StartTime->GetSeconds());
			}

			bIsPlaying = ProxyPlayer.IsValid() && ProxyPlayer->IsPlayerValid() && !ProxyPlayer->IsFinished();
			return bIsPlaying;
		}

		FOperatorSettings OperatorSettings;
		FNodeRenderCost CostReporter;

		// Inputs
		FTriggerReadRef PlayTrigger;
		FTriggerReadRef StopTrigger;
		FWaveAssetReadRef WaveAsset;
		FTimeReadRef StartTime;
		FFloatReadRef PitchShift;
		FBoolReadRef bLoop;
		FTimeReadRef LoopStartTime;
		FTimeReadRef LoopDuration;
		const bool bMaintainAudioSync;

		// Outputs
		FChannelAgnosticTypeWriteRef OutputAudio;
		FTriggerWriteRef TriggerOnDone;
		FTriggerWriteRef TriggerOnNearlyDone;
		FTriggerWriteRef TriggerOnLooped;
		FTriggerWriteRef TriggerOnCuePoint;
		FInt32WriteRef CuePointID;
		FStringWriteRef CuePointLabel;
		FFloatWriteRef LoopPercent;
		FFloatWriteRef PlaybackLocation;
		FTimeWriteRef PlaybackTime;
		FBoolWriteRef IsPlayingAudio;

		// Internal state
		TSharedPtr<const FSoundWaveData> CurrentSoundWaveData;
		bool bIsPlaying = false;
		bool bDidWaveRenderThisBlock = false;
		FWaveAsset CurrentWaveAsset;
		TUniquePtr<FSoundWaveProxyPlayer> ProxyPlayer;

		/** The source's CAT layout, and its channel count. Null means CAT cannot name it, so nothing renders. */
		TSharedPtr<const Audio::FDiscreteChannelTypeFamily> SourceLayout;

		/** Resolved for the current source layout, and the only transcode state worth keeping. */
		Audio::ChannelAgnosticTranscoder::FTranscoder Transcoder;

		TOptional<Audio::FChannelAgnosticType> SourceScratch;

		// The part of a block rendered after a mid-block layout change, mixed onto what was flushed before it.
		TOptional<FChannelAgnosticType> SwitchScratch;
		bool bInSubblocks = false;
		bool bFlushedThisBlock = false;
	};
} // namespace Metasound::CatWavePlayer

namespace Metasound
{
	using FCatWavePlayerNode = TNodeFacade<Metasound::CatWavePlayer::FCatWavePlayerOperator>;
	METASOUND_REGISTER_NODE_AND_CONFIGURATION(FCatWavePlayerNode, FMetasoundCatWavePlayerNodeConfiguration);
}

FMetasoundCatWavePlayerNodeConfiguration::FMetasoundCatWavePlayerNodeConfiguration() = default;

TSharedPtr<const Metasound::IOperatorData> FMetasoundCatWavePlayerNodeConfiguration::GetOperatorData() const
{
	using namespace Metasound::CatWavePlayer;
	TSharedRef<FCatWavePlayerOperatorData> Data = MakeShared<FCatWavePlayerOperatorData>();
	Data->Format = Format;
	Data->CustomFormat = CustomFormat;
	return Data;
}

#undef LOCTEXT_NAMESPACE
