// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundWavePlayerNodeV2.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundEngineNodesNames.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundLog.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTime.h"
#include "MetasoundTrigger.h"
#include "MetasoundTrace.h"
#include "MetasoundWave.h"
#include "Sound/SoundWaveProxyPlayer.h"

#define LOCTEXT_NAMESPACE "MetasoundWaveNode"

namespace Metasound
{
	namespace Inputs
	{
		METASOUND_PARAM(Play, "Play", "Play the wave player.");
		METASOUND_PARAM(Stop, "Stop", "Stop the wave player.");
		METASOUND_PARAM(WaveAsset, "Wave Asset", "The wave asset to be real-time decoded.");
		METASOUND_PARAM(StartTime, "Start Time", "Time (in seconds) into the wave asset to start (seek) the wave asset.");
		METASOUND_PARAM(PitchShift, "Pitch Shift", "The pitch shift to use for the wave asset in semitones.");
		METASOUND_PARAM(Loop, "Loop", "Whether or not to loop between the start and specified end times.");
		METASOUND_PARAM(LoopStartTime, "Loop Start", "When to start the loop");
		METASOUND_PARAM(LoopDuration, "Loop Duration", "The duration of the loop when wave player is enabled for looping. A negative value will loop the whole wave asset.");
		METASOUND_PARAM(MaintainAudioSync, "Maintain Audio Sync", "Force audio to seek to maintain sample accurate playback even if the source audio is latent")
	}

	namespace Outputs
	{
		METASOUND_PARAM(OnPlay, "On Play", "Triggers when Play is triggered.");
		METASOUND_PARAM(OnFinished, "On Finished", "Triggers when the wave played has finished playing or Stop is Triggered");
		METASOUND_PARAM(OnNearlyFinished, "On Nearly Finished", "Triggers when the wave played has almost finished playing (the block before it finished). Allows time for logic to trigger different variations to play seamlessly.");
		METASOUND_PARAM(OnLooped, "On Looped", "Triggers when the wave player has looped.");
		METASOUND_PARAM(OnCuePoint, "On Cue Point", "Triggers when a wave cue point was hit during playback.");
		METASOUND_PARAM(CuePointID, "Cue Point ID", "The cue point ID that was triggered");
		METASOUND_PARAM(CuePointLabel, "Cue Point Label", "The cue point label that was triggered (if there was a label parsed in the imported .wav file)");
		METASOUND_PARAM(LoopProgress, "Loop Percent", "Returns the current playback progress as a value between (0-1) given the loop start and the loop duration if looping is enabled");
		METASOUND_PARAM(PlaybackProgress, "Playback Location", "Returns the current absolute playback progress of the wave playback as a value between (0-1) based on the total wave duration");
		METASOUND_PARAM(PlaybackTime, "Playback Time", "Returns the current absolute playback time of the wave");

		namespace Audio
		{
			METASOUND_PARAM(Mono, "Out Mono", "The mono channel audio output.")
			METASOUND_PARAM(Left, "Out Left", "The left channel audio output.")
			METASOUND_PARAM(Right, "Out Right", "The right channel audio output.")
			METASOUND_PARAM(FrontRight, "Out Front Right", "The front right channel audio output.")
			METASOUND_PARAM(FrontLeft, "Out Front Left", "The front left channel audio output.")
			METASOUND_PARAM(FrontCenter, "Out Front Center", "The front center channel audio output.")
			METASOUND_PARAM(LowFrequency, "Out Low Frequency", "The low frequency channel audio output.")
			METASOUND_PARAM(SideRight, "Out Side Right", "The side right channel audio output.")
			METASOUND_PARAM(SideLeft, "Out Side Left", "The side left channel audio output.")
			METASOUND_PARAM(BackRight, "Out Back Right", "The back right channel audio output.")
			METASOUND_PARAM(BackLeft, "Out Back Left", "The back left channel audio output.")
		}
	}

	class FWavePlayerOperatorV2 : public TExecutableOperator<FWavePlayerOperatorV2>
	{
	public:

		struct FInputs
		{
			FTriggerReadRef PlayTrigger;
			FTriggerReadRef StopTrigger;
			FWaveAssetReadRef WaveAsset;
			FTimeReadRef StartTime;
			FFloatReadRef PitchShift;
			FBoolReadRef Loop;
			FTimeReadRef LoopStartTime;
			FTimeReadRef LoopDuration;
			bool bMaintainAudioSync;
		};
		
		struct FOutputs
		{
			FTriggerWriteRef OnFinished;
			FTriggerWriteRef OnLooped;
			FTimeWriteRef PlaybackTime;

			TArray<FAudioBufferWriteRef> Audio;

			FTriggerWriteRef OnNearlyFinished;
			FTriggerWriteRef OnCuePoint;
			FInt32WriteRef CuePointID;
			FStringWriteRef CuePointLabel;
			FFloatWriteRef LoopProgress;
			FFloatWriteRef PlaybackProgress;

			FOutputs(const FOperatorSettings& InOperatorSettings, int32 NumChannels)
				: OnFinished(FTriggerWriteRef::CreateNew(InOperatorSettings))
				, OnLooped(FTriggerWriteRef::CreateNew(InOperatorSettings))
				, PlaybackTime(FTimeWriteRef::CreateNew(0.0f))
				, OnNearlyFinished(FTriggerWriteRef::CreateNew(InOperatorSettings))
				, OnCuePoint(FTriggerWriteRef::CreateNew(InOperatorSettings))
				, CuePointID(FInt32WriteRef::CreateNew(0))
				, CuePointLabel(FStringWriteRef::CreateNew(TEXT("")))
				, LoopProgress(FFloatWriteRef::CreateNew(0.0f))
				, PlaybackProgress(FFloatWriteRef::CreateNew(0.0f))
			{
				for (int32 Idx = 0; Idx < NumChannels; ++Idx)
				{
					Audio.Add(
						FAudioBufferWriteRef::CreateNew(InOperatorSettings)
					);
				}
			}

			void ZeroBuffers()
			{
				for (int32 Idx = 0; Idx < Audio.Num(); ++Idx)
				{
					Audio[Idx]->Zero();
				}
			}

			void Reset(const FResetParams& ResetParams, int32 NumChannels)
			{
				for (int32 Idx = 0; Idx < Audio.Num(); ++Idx)
				{
					Audio[Idx]->Zero();
				}

				OnFinished->Reset();
				OnLooped->Reset();
				OnNearlyFinished->Reset();
				OnCuePoint->Reset();
				*CuePointID = 0;
				*CuePointLabel = TEXT("");
				*LoopProgress = 0.0f;
				*PlaybackProgress = 0.0f;
				*PlaybackTime = FTime(0.0f);
			}
		};

		static const FNodeClassName& GetNodeClassName(FName VariantName)
		{
			static const FName NodeName = TEXT("Wave Player V2");
			static const TMap<FName, FNodeClassName> ClassNames
			{
				{ EngineNodes::MonoVariant, { EngineNodes::Namespace, NodeName, EngineNodes::MonoVariant } },
				{ EngineNodes::StereoVariant, { EngineNodes::Namespace, NodeName, EngineNodes::StereoVariant } },
				{ EngineNodes::QuadVariant, { EngineNodes::Namespace, NodeName, EngineNodes::QuadVariant } },
				{ EngineNodes::FiveDotOneVariant, { EngineNodes::Namespace, NodeName, EngineNodes::FiveDotOneVariant } },
				{ EngineNodes::SevenDotOneVariant, { EngineNodes::Namespace, NodeName, EngineNodes::SevenDotOneVariant } },
			};
			check(ClassNames.Contains(VariantName));
			return ClassNames[VariantName];
		}

		static const FNodeClassMetadata& GetNodeInfo()
		{
			auto InitNodeInfo = []() -> FNodeClassMetadata
				{
					FNodeClassMetadata Info;
					Info.ClassName        = GetNodeClassName(EngineNodes::MonoVariant);
					Info.MajorVersion     = 1;
					Info.MinorVersion     = 0;
					Info.DisplayName      = METASOUND_LOCTEXT("MetasoundWavePlayerV2Node_StereoDisplayName", "Wave Player V2 (1.0, Mono) (Exp.)");
					Info.Description      = METASOUND_LOCTEXT("WavePlayerV2_Description", "Plays a wave asset. The wave's channel configurations will be up or down mixed to match the wave players audio channel format.");
					Info.Author           = PluginAuthor;
					Info.PromptIfMissing  = PluginNodeMissingPrompt;
					Info.DefaultInterface = GetVertexInterface();
					Info.Keywords         = { METASOUND_LOCTEXT("WavePlayerV2Keyword_Sound", "Sound")
											, METASOUND_LOCTEXT("WavePlayerV2Keyword_Cue", "Cue")};
					return Info;
				};

			static const FNodeClassMetadata Info = InitNodeInfo();
			return Info;
		}

		static const FVertexInterface& GetVertexInterface()
		{
			using namespace Metasound;

			auto CreateVertexInterface = []() -> FVertexInterface
				{
					FInputVertexInterface InputVertexInterface {
						TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(Inputs::Play)),
						TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(Inputs::Stop)),
						TInputDataVertex<FWaveAsset>(METASOUND_GET_PARAM_NAME_AND_METADATA(Inputs::WaveAsset)),
						TInputDataVertex<FTime>(METASOUND_GET_PARAM_NAME_AND_METADATA(Inputs::StartTime), 0.0f),
						TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(Inputs::PitchShift), 0.0f),
						TInputDataVertex<bool>(METASOUND_GET_PARAM_NAME_AND_METADATA(Inputs::Loop), false),
						TInputDataVertex<FTime>(METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(Inputs::LoopStartTime), 0.0f),
						TInputDataVertex<FTime>(METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(Inputs::LoopDuration), -1.0f),
						TInputConstructorVertex<bool>(METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(Inputs::MaintainAudioSync), false)
					};
			
					FOutputVertexInterface OutputVertexInterface;
					OutputVertexInterface.Add(TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(Outputs::OnPlay)));
					OutputVertexInterface.Add(TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(Outputs::OnFinished)));
					OutputVertexInterface.Add(TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(Outputs::OnLooped)));
					OutputVertexInterface.Add(TOutputDataVertex<FTime>(METASOUND_GET_PARAM_NAME_AND_METADATA(Outputs::PlaybackTime)));
					OutputVertexInterface.Add(TOutputDataVertex<FAudioBuffer>(METASOUND_GET_PARAM_NAME_AND_METADATA(Outputs::Audio::Mono)));

					OutputVertexInterface.Add(TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(Outputs::OnNearlyFinished)));
					OutputVertexInterface.Add(TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(Outputs::OnCuePoint)));
					OutputVertexInterface.Add(TOutputDataVertex<int32>(METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(Outputs::CuePointID)));
					OutputVertexInterface.Add(TOutputDataVertex<FString>(METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(Outputs::CuePointLabel)));
					OutputVertexInterface.Add(TOutputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(Outputs::LoopProgress)));
					OutputVertexInterface.Add(TOutputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA_ADVANCED(Outputs::PlaybackProgress)));

					return FVertexInterface(InputVertexInterface, OutputVertexInterface);
				};

			static const FVertexInterface Interface = CreateVertexInterface();
			return Interface;
		}
		
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			FInputs Inputs
			{
				InParams.InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(Inputs::Play), InParams.OperatorSettings),
				InParams.InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(Inputs::Stop), InParams.OperatorSettings),
				InParams.InputData.GetOrCreateDefaultDataReadReference<FWaveAsset>(METASOUND_GET_PARAM_NAME(Inputs::WaveAsset), InParams.OperatorSettings),
				InParams.InputData.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(Inputs::StartTime), InParams.OperatorSettings),
				InParams.InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(Inputs::PitchShift), InParams.OperatorSettings),
				InParams.InputData.GetOrCreateDefaultDataReadReference<bool>(METASOUND_GET_PARAM_NAME(Inputs::Loop), InParams.OperatorSettings),
				InParams.InputData.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(Inputs::LoopStartTime), InParams.OperatorSettings),
				InParams.InputData.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(Inputs::LoopDuration), InParams.OperatorSettings),
				InParams.InputData.GetOrCreateDefaultValue<bool>(METASOUND_GET_PARAM_NAME(Inputs::MaintainAudioSync), InParams.OperatorSettings),
			};

			FOutputs Outputs(InParams.OperatorSettings, 1);

			return MakeUnique<FWavePlayerOperatorV2>(InParams, MoveTemp(Inputs), MoveTemp(Outputs));
		}
		
		FWavePlayerOperatorV2(const FBuildOperatorParams& InParams, FInputs&& InInputs, FOutputs&& InOutputs)
			: OperatorSettings(InParams.OperatorSettings)
			, CostReporter(InParams.GraphRenderCost ? InParams.GraphRenderCost->AddNode(InParams.Node.GetInstanceID(), InParams.Environment) : FNodeRenderCost{})
			, Inputs(MoveTemp(InInputs))
			, Outputs(MoveTemp(InOutputs))
		{
			const float SampleRate = InParams.OperatorSettings.GetSampleRate();
			const int32 NumChannels = Outputs.Audio.Num();
			FSoundWaveProxyPlayer::FSettings PlayerSettings(SampleRate, NumChannels);
			PlayerSettings.bMaintainAudioSync = Inputs.bMaintainAudioSync;
			ProxyPlayer = FSoundWaveProxyPlayer::Create(PlayerSettings);

			// setup buffer views
			for (int32 Idx = 0; Idx < NumChannels; ++Idx)
			{
				MultiChannelOutputView.Emplace(Outputs.Audio[Idx]->GetData(), Outputs.Audio[Idx]->Num());
			}
		}

		void Reset(const IOperator::FResetParams& ResetParams)
		{
			ensure(ProxyPlayer->GetOutputSampleRate() == ResetParams.OperatorSettings.GetSampleRate());
			ensure(ProxyPlayer->GetOutputNumChannels() == Outputs.Audio.Num());
			OperatorSettings = ResetParams.OperatorSettings;
			Outputs.Reset(ResetParams, Outputs.Audio.Num());
			
            const float SampleRate = ResetParams.OperatorSettings.GetSampleRate();
            const int32 NumChannels = Outputs.Audio.Num();
			FSoundWaveProxyPlayer::FSettings PlayerSettings(SampleRate, NumChannels);
			PlayerSettings.bMaintainAudioSync = Inputs.bMaintainAudioSync;
			ProxyPlayer->Reset(PlayerSettings);

			CurrentWaveAsset = FWaveAsset();
			CurrentSoundWaveData.Reset();

			bIsPlaying = false;
			bDidRenderThisBlock = false;
		}

		virtual void BindInputs(FInputVertexInterfaceData& InVertexData) override
		{
			InVertexData.BindReadVertex(Inputs::PlayName, Inputs.PlayTrigger);
			InVertexData.BindReadVertex(Inputs::StopName, Inputs.StopTrigger);
			InVertexData.BindReadVertex(Inputs::WaveAssetName, Inputs.WaveAsset);
			InVertexData.BindReadVertex(Inputs::StartTimeName, Inputs.StartTime);
			InVertexData.BindReadVertex(Inputs::PitchShiftName, Inputs.PitchShift);
			InVertexData.BindReadVertex(Inputs::LoopName, Inputs.Loop);
			InVertexData.BindReadVertex(Inputs::LoopStartTimeName, Inputs.LoopStartTime);
			InVertexData.BindReadVertex(Inputs::LoopDurationName, Inputs.LoopDuration);
			InVertexData.SetValue(Inputs::MaintainAudioSyncName, Inputs.bMaintainAudioSync);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InVertexData) override
		{
			int32 NumChannels = Outputs.Audio.Num();
			const TArray<FName>& BufferNames = GetOutputAudioBufferNames(NumChannels);
			check(BufferNames.Num() == NumChannels);
			for (int32 Idx = 0; Idx < NumChannels; ++Idx)
			{
				InVertexData.BindReadVertex(BufferNames[Idx], Outputs.Audio[Idx]);
			}

			// bind the input play trigger to the output play trigger to pass through the triggers
			InVertexData.BindReadVertex(Outputs::OnPlayName, Inputs.PlayTrigger);
			InVertexData.BindReadVertex(Outputs::OnFinishedName, Outputs.OnFinished);
			InVertexData.BindReadVertex(Outputs::OnLoopedName, Outputs.OnLooped);
			InVertexData.BindReadVertex(Outputs::PlaybackTimeName, Outputs.PlaybackTime);

			InVertexData.BindReadVertex(Outputs::OnNearlyFinishedName, Outputs.OnNearlyFinished);
			InVertexData.BindReadVertex(Outputs::OnCuePointName, Outputs.OnCuePoint);
			InVertexData.BindReadVertex(Outputs::CuePointIDName, Outputs.CuePointID);
			InVertexData.BindReadVertex(Outputs::CuePointLabelName, Outputs.CuePointLabel);
			InVertexData.BindReadVertex(Outputs::PlaybackProgressName, Outputs.PlaybackProgress);
			InVertexData.BindReadVertex(Outputs::LoopProgressName, Outputs.LoopProgress);
		}

		static const TArray<FName>& GetOutputAudioBufferNames(int32 NumChannels)
		{
			static const TArray<FName> None;
			static const TArray<FName> Mono { Outputs::Audio::MonoName };
			static const TArray<FName> Stereo
			{
				Outputs::Audio::LeftName,
				Outputs::Audio::RightName
			};
			static const TArray<FName> Quad
			{
				Outputs::Audio::FrontLeftName,
				Outputs::Audio::FrontRightName,
				Outputs::Audio::SideLeftName,
				Outputs::Audio::SideRightName
			};
			static const TArray<FName> FiveDotOne
			{
				Outputs::Audio::FrontLeftName,
				Outputs::Audio::FrontRightName,
				Outputs::Audio::FrontCenterName,
				Outputs::Audio::LowFrequencyName,
				Outputs::Audio::SideLeftName,
				Outputs::Audio::SideRightName
			};
			static const TArray<FName> SevenDotOne
			{
				Outputs::Audio::FrontLeftName,
				Outputs::Audio::FrontRightName,
				Outputs::Audio::FrontCenterName,
				Outputs::Audio::LowFrequencyName,
				Outputs::Audio::SideLeftName,
				Outputs::Audio::SideRightName,
				Outputs::Audio::BackLeftName,
				Outputs::Audio::BackRightName
			};
			switch (NumChannels)
			{
			case 1:
				return Mono;
			case 2:
				return Stereo;
			case 4:
				return Quad;
			case 6:
				return FiveDotOne;
			case 8:
				return SevenDotOne;
			default:
				checkNoEntry();
				return None;
			}
		}

		void Execute()
		{
			METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE(Metasound::FWavePlayerOperatorV2::Execute);

			Outputs.OnFinished->AdvanceBlock();
			Outputs.OnNearlyFinished->AdvanceBlock();
			Outputs.OnCuePoint->AdvanceBlock();
			Outputs.OnLooped->AdvanceBlock();

			bDidRenderThisBlock = false;
			
			if (ProxyPlayer.IsValid())
			{
				ProxyPlayer->SetSpeed(CalculateSpeedFromPitchShift());
				ProxyPlayer->SetLoop(*Inputs.Loop, Inputs.LoopStartTime->GetSeconds(), Inputs.LoopDuration->GetSeconds());
				ExecuteSubblocks();
				*Outputs.LoopProgress = ProxyPlayer->GetLoopProgress();
				*Outputs.PlaybackProgress = ProxyPlayer->GetPlaybackProgress();
				*Outputs.PlaybackTime = FTime::FromSeconds(ProxyPlayer->GetCurrentPlaybackTimeSeconds());
			}
			else
			{
				*Outputs.LoopProgress = 0.0f;
				*Outputs.PlaybackProgress = 0.0f;
				*Outputs.PlaybackTime = FTime::FromSeconds(0.0f);
				ZeroFrameRange(0, OperatorSettings.GetNumFramesPerBlock());
			}

			if (bDidRenderThisBlock)
			{
				CostReporter.SetRenderCost(1.0f);
			}
		}

	private:

		void ExecuteSubblocks()
		{
#if UE_USOUNDWAVE_HOT_RELOADING_ENABLED
			// hot reload sound
			if (bIsPlaying && Inputs.WaveAsset->IsSoundWaveValid()
				&& Inputs.WaveAsset->GetWaveProxy()
				&& !Inputs.WaveAsset->GetWaveProxy()->IsLatestData(CurrentSoundWaveData.Get()))
			{
				StartPlaying();
			}
#endif // UE_USOUNDWAVE_HOT_RELOADING_ENABLED
			
			// Parse triggers and render audio
			int32 PlayTrigIndex = 0;
			int32 NextPlayFrame = 0;
			const int32 NumPlayTrigs = Inputs.PlayTrigger->NumTriggeredInBlock();

			int32 StopTrigIndex = 0;
			int32 NextStopFrame = 0;
			const int32 NumStopTrigs = Inputs.StopTrigger->NumTriggeredInBlock();

			int32 CurrAudioFrame = 0;
			int32 NextAudioFrame = 0;
			const int32 LastAudioFrame = OperatorSettings.GetNumFramesPerBlock() - 1;
			const int32 NoTrigger = OperatorSettings.GetNumFramesPerBlock() << 1;

			while (NextAudioFrame < LastAudioFrame)
			{
				// get the next Play and Stop indices
				// (play)
				if (PlayTrigIndex < NumPlayTrigs)
				{
					NextPlayFrame = (*Inputs.PlayTrigger)[PlayTrigIndex];
				}
				else
				{
					NextPlayFrame = NoTrigger;
				}

				// (stop)
				if (StopTrigIndex < NumStopTrigs)
				{
					NextStopFrame = (*Inputs.StopTrigger)[StopTrigIndex];
				}
				else
				{
					NextStopFrame = NoTrigger;
				}

				// determine the next audio frame we are going to render up to
				NextAudioFrame = FMath::Min(NextPlayFrame, NextStopFrame);

				// no more triggers, rendering to the end of the block
				if (NextAudioFrame == NoTrigger)
				{
					NextAudioFrame = OperatorSettings.GetNumFramesPerBlock();
				}

				// render audio (while loop handles looping audio)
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

				// execute the next trigger
				if (CurrAudioFrame == NextPlayFrame)
				{
					StartPlaying();
					if (!bIsPlaying)
					{
						Outputs.OnFinished->TriggerFrame(CurrAudioFrame);
					}

					++PlayTrigIndex;
				}

				if (CurrAudioFrame == NextStopFrame)
				{
					bIsPlaying = false;
					Outputs.OnFinished->TriggerFrame(CurrAudioFrame);
					++StopTrigIndex;
				}
			}
		}

		void StartPlaying()
		{
			check(ProxyPlayer.IsValid());
			CurrentWaveAsset = *Inputs.WaveAsset;
			TSharedPtr<const FSoundWaveProxy> Proxy = CurrentWaveAsset.GetWaveProxy();
			if(Proxy)
			{
				CurrentSoundWaveData = Proxy->GetSoundWaveDataRef().ToSharedPtr();
			}
			else
			{
				CurrentSoundWaveData.Reset();
			}
			
			if (CurrentSoundWaveData && ProxyPlayer->SetSoundWave(CurrentSoundWaveData.ToSharedRef()))
			{
				ProxyPlayer->SetSpeed(CalculateSpeedFromPitchShift());
				ProxyPlayer->SetLoop(*Inputs.Loop, Inputs.LoopStartTime->GetSeconds(), Inputs.LoopDuration->GetSeconds());
				ProxyPlayer->SeekToTime(Inputs.StartTime->GetSeconds());
			}

			bIsPlaying = Proxy.IsValid() && ProxyPlayer.IsValid() && ProxyPlayer->IsPlayerValid() && !ProxyPlayer->IsFinished();
		}

		void RenderFrameRange(int32 StartFrame, int32 EndFrame)
		{
			check(ProxyPlayer.IsValid());
			check(ProxyPlayer->IsPlayerValid());
			check(bIsPlaying);
			const int32 NumFramesToGenerate = EndFrame - StartFrame;
			bDidRenderThisBlock = true;

			TArray<FSoundWaveProxyPlayer::FSourceEvent> SourceEvents;
			if (NumFramesToGenerate > 0)
			{
				Audio::FMultichannelBufferView OutputSlice = Audio::SliceMultichannelBufferView(MultiChannelOutputView, StartFrame, NumFramesToGenerate);
				ProxyPlayer->RenderMultiChannelAudio(StartFrame, OutputSlice, SourceEvents);
				bIsPlaying = !ProxyPlayer->IsFinished();
			}

			for (const FSoundWaveProxyPlayer::FSourceEvent& SourceEvent : SourceEvents)
			{
				switch (SourceEvent.Type)
				{
				case FSoundWaveProxyPlayer::FSourceEvent::Loop:
					Outputs.OnLooped->TriggerFrame(SourceEvent.OutputFrameIndex);
					break;
				case FSoundWaveProxyPlayer::FSourceEvent::OnNearlyFinished:
					Outputs.OnNearlyFinished->TriggerFrame(SourceEvent.OutputFrameIndex);
					break;
				case FSoundWaveProxyPlayer::FSourceEvent::OnFinished:
					Outputs.OnFinished->TriggerFrame(SourceEvent.OutputFrameIndex);
					break;
				case FSoundWaveProxyPlayer::FSourceEvent::CuePoint:
					{
						check(ProxyPlayer->GetCuePoints().IsValidIndex(SourceEvent.CuePointIndex));
						const FSoundWaveCuePoint& CuePoint = ProxyPlayer->GetCuePoints()[SourceEvent.CuePointIndex];
						*Outputs.CuePointID = CuePoint.CuePointID;
						*Outputs.CuePointLabel = CuePoint.Label;
						Outputs.OnCuePoint->TriggerFrame(SourceEvent.OutputFrameIndex);
					}
					break;
				}
			}
		}

		void ZeroFrameRange(int32 StartFrame, int32 EndFrame)
		{
			const int32 NumFramesToZero = EndFrame - StartFrame;
			if (NumFramesToZero > 0)
			{
				Audio::FMultichannelBufferView OutputSlice = Audio::SliceMultichannelBufferView(MultiChannelOutputView, StartFrame, NumFramesToZero);
				for (TArrayView<float>& Audio : OutputSlice)
				{
					FMemory::Memset(Audio.GetData(), 0, Audio.Num() * Audio.GetTypeSize());
				}
			}	
		}

		float GetPitchShiftClamped() const
		{
			static constexpr float MaxAbsPitchShiftInOctaves = 6.0f;
			return FMath::Clamp(*Inputs.PitchShift, -12.0f * MaxAbsPitchShiftInOctaves, 12.0f * MaxAbsPitchShiftInOctaves);
		}

		float CalculateSpeedFromPitchShift() const
		{
			return FMath::Pow(2.0f, GetPitchShiftClamped() / 12.0f);
		}

		FOperatorSettings OperatorSettings;
		FNodeRenderCost CostReporter;
		FInputs Inputs;
		FOutputs Outputs;

		bool bIsPlaying = false;
		bool bDidRenderThisBlock = false;

		FWaveAsset CurrentWaveAsset;
		TSharedPtr<const FSoundWaveData> CurrentSoundWaveData;
		TUniquePtr<FSoundWaveProxyPlayer> ProxyPlayer;
		TArray<TArrayView<float>> MultiChannelOutputView;
	};

	// using FMonoWavePlayerNodeV2 = Metasound::TNodeFacade<FWavePlayerOperatorV2>;
	// METASOUND_REGISTER_NODE(FMonoWavePlayerNodeV2);

	TUniquePtr<IOperator> Nodes::WavePlayerV2::CreateOperator(int32 NumChannels, const FBuildOperatorParams& InParams, FBuildResults& OutResults)
	{
		check(FWavePlayerOperatorV2::GetOutputAudioBufferNames(NumChannels).Num() == NumChannels);
		
		FWavePlayerOperatorV2::FInputs Inputs
		{
			InParams.InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(Inputs::Play), InParams.OperatorSettings),
			InParams.InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(Inputs::Stop), InParams.OperatorSettings),
			InParams.InputData.GetOrCreateDefaultDataReadReference<FWaveAsset>(METASOUND_GET_PARAM_NAME(Inputs::WaveAsset), InParams.OperatorSettings),
			InParams.InputData.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(Inputs::StartTime), InParams.OperatorSettings),
			InParams.InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(Inputs::PitchShift), InParams.OperatorSettings),
			InParams.InputData.GetOrCreateDefaultDataReadReference<bool>(METASOUND_GET_PARAM_NAME(Inputs::Loop), InParams.OperatorSettings),
			InParams.InputData.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(Inputs::LoopStartTime), InParams.OperatorSettings),
			InParams.InputData.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(Inputs::LoopDuration), InParams.OperatorSettings),
			InParams.InputData.GetOrCreateDefaultValue<bool>(METASOUND_GET_PARAM_NAME(Inputs::MaintainAudioSync), InParams.OperatorSettings),
		};

		FWavePlayerOperatorV2::FOutputs Outputs(InParams.OperatorSettings, NumChannels);

		return MakeUnique<FWavePlayerOperatorV2>(InParams, MoveTemp(Inputs), MoveTemp(Outputs));
	}
}

#undef LOCTEXT_NAMESPACE