// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMusicEnvironmentMetronome.h"

#include "MetasoundBuilderSubsystem.h"
#include "MetasoundStandardNodesNames.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "HarmonixMetasound/Components/MusicClockComponent.h"
#include "HarmonixMetasound/Nodes/MetronomeNode.h"
#include "HarmonixMetasound/Nodes/MidiClockSubdivisionTriggerNode.h"
#include "HarmonixMetasound/Nodes/MusicSeekTargetBuilder.h"
#include "HarmonixMetasound/Nodes/TriggerToTransportNode.h"

namespace HarmonixMovieSceneMetronome
{
	static const FLazyName BuilderName(TEXT("HarmonixMovieMetronomeBuilder"));
}

bool UHarmonixMusicEnvironmentMetronome::Initialize(UWorld* InWorld)
{
	if (!bMetasoundIsPlaying)
	{
		if (!BuildAndStartMetasound(InWorld))
			return false;
	}
	return true;
}

void UHarmonixMusicEnvironmentMetronome::Tick(float DeltaSecs)
{
	if (MusicClockComponent)
	{
		MusicClockComponent->TickComponentInternal();
	}
}

void UHarmonixMusicEnvironmentMetronome::Start(double FromSeconds)
{
	UE_LOG(LogMIDI, Verbose, TEXT("UHarmonixMusicEnvironmentMetronome: Starting Metronome at %f seconds"), FromSeconds);

	if (!AudioComponent || !MusicClockComponent)
	{
		return;
	}

	FAudioParameter SeekTargetMs(TEXT("SeekTarget"), static_cast<float>(FromSeconds * 1000.0f));
	AudioComponent->Activate();
	AudioComponent->SetParameter(MoveTemp(SeekTargetMs));
	AudioComponent->SetTriggerParameter(TEXT("PlayMetronome"));
	MusicClockComponent->Start();
}

void UHarmonixMusicEnvironmentMetronome::Seek(double ToSeconds)
{
}

void UHarmonixMusicEnvironmentMetronome::Stop()
{
	UE_LOG(LogMIDI, Verbose, TEXT("UHarmonixMusicEnvironmentMetronome: Stopping Metronome"));

	if (MusicClockComponent)
	{
		MusicClockComponent->Stop();
	}
	if (AudioComponent)
	{
		AudioComponent->SetTriggerParameter(TEXT("StopMetronome"));
		AudioComponent->Deactivate();
	}
}

void UHarmonixMusicEnvironmentMetronome::Pause()
{
	if (AudioComponent)
	{
		AudioComponent->SetTriggerParameter(TEXT("PauseMetronome"));
	}
}

void UHarmonixMusicEnvironmentMetronome::Resume()
{
	if (AudioComponent)
	{
		AudioComponent->SetTriggerParameter(TEXT("ContinueMetronome"));
	}
}

float UHarmonixMusicEnvironmentMetronome::GetCurrentTempo()
{
	return CurrentTempo;
}

double UHarmonixMusicEnvironmentMetronome::GetCurrentPositionSeconds()
{
	return 0.0;
}

FMusicalTime UHarmonixMusicEnvironmentMetronome::GetMusicalTime() const
{
	FMusicalTime MusicalTime;
	if (MusicClockComponent)
	{
		return MusicClockComponent->GetMusicalTime();
	}
	return MusicalTime;
}

int32 UHarmonixMusicEnvironmentMetronome::GetAbsoluteTickPosition() const
{
	if (MusicClockComponent)
	{
		return MusicClockComponent->GetAbsoluteTickPosition();
	}
	return 0;
}

FMusicalTime UHarmonixMusicEnvironmentMetronome::GetMusicalTimeWithSourceSpaceOffset(const FMusicalTime& Offset) const
{
	FMusicalTime MusicalTime;
	if (MusicClockComponent)
	{
		return MusicClockComponent->GetMusicalTimeWithSourceSpaceOffset(Offset);
	}
	return MusicalTime;
}

int32 UHarmonixMusicEnvironmentMetronome::GetAbsoluteTickPositionWithSourceSpaceOffset(const FMusicalTime& Offset) const
{
	if (MusicClockComponent)
	{
		return MusicClockComponent->GetAbsoluteTickPositionWithSourceSpaceOffset(Offset);
	}
	return 0;
}

FMusicalTime UHarmonixMusicEnvironmentMetronome::Quantize(const FMusicalTime& MusicalTime, int32 QuantizationInterval, UFrameBasedMusicMap::EQuantizeDirection Direction) const
{
	if (!MusicClockComponent)
	{
		return MusicalTime;
	}
	else
	{
		return MusicClockComponent->Quantize(MusicalTime, QuantizationInterval, Direction);
	}
}

void UHarmonixMusicEnvironmentMetronome::BeginDestroy()
{
	if (MusicClockComponent)
	{
		MusicClockComponent->EndPlayInternal();
	}
	UObject::BeginDestroy();
}

void UHarmonixMusicEnvironmentMetronome::OnMusicMapSet()
{
}

bool UHarmonixMusicEnvironmentMetronome::OnSetTempo(float Bpm)
{
	if (!AudioComponent)
	{
		return false;
	}
	FAudioParameter TempoParam(TEXT("Tempo"), Bpm);
	AudioComponent->SetParameter(MoveTemp(TempoParam));
	CurrentTempo = Bpm;
	return true;
}

bool UHarmonixMusicEnvironmentMetronome::BuildAndStartMetasound(UWorld* InWorld)
{
	if (!BuildMetasound())
	{
		return false;
	}
	AudioComponent = NewObject<UAudioComponent>(this, "MetronomeAudio", RF_Transient);
	AudioComponent->SetUISound(true);
	SourceBuilder->Audition(this, AudioComponent, {});

	MusicClockComponent = NewObject<UMusicClockComponent>(this, "MetronomeClock", RF_Transient);
	MusicClockComponent->MetasoundOutputName = TEXT("MIDI Clock");
	MusicClockComponent->ConnectToMetasoundOnAudioComponent(AudioComponent);
	MusicClockComponent->Start();
	MusicClockComponent->BeginPlayInternal();

	if (MusicMap)
	{
		OnSetTempo(MusicMap->GetInitialTempo());
	}
	
	bMetasoundIsPlaying = true;
	return true;
}

bool UHarmonixMusicEnvironmentMetronome::BuildMetasound()
{
	using namespace HarmonixMetasound::Nodes;

	if (UMetaSoundBuilderSubsystem* MetaSoundBuilder = GEngine->GetEngineSubsystem<UMetaSoundBuilderSubsystem>())
	{
		FMetaSoundBuilderNodeOutputHandle Out;
		FMetasoundFrontendLiteral IntLiteral;
		EMetaSoundBuilderResult Result;
		
		SourceBuilder = MetaSoundBuilder->CreateSourceBuilder(HarmonixMovieSceneMetronome::BuilderName, OnPlayNodeOutput, OnFinishedNodeInput, AudioOutNodeInputs, Result, EMetaSoundOutputAudioFormat::Mono, false);
		MetaSoundBuilder->RegisterSourceBuilder(HarmonixMovieSceneMetronome::BuilderName, SourceBuilder);
		if (!ensureMsgf(Result == EMetaSoundBuilderResult::Succeeded, TEXT("Unable to create the metasound source builder for the HarmonixMovieSceneMetronome!")))
		{
			return false;
		}

		// Make the nodes and set their un-wired inputs to appropriate values...
		if (!AddGraphInput(TEXT("BeepGain"), 0.25f).IsSet()) { return false; }
		if (!AddGraphInput(TEXT("Tempo"), 120.0f).IsSet()) { return false; }
		if (!AddGraphInput(TEXT("SeekTarget"), 0.0f).IsSet()) { return false; }
		if (!AddGraphInputTrigger(TEXT("PlayMetronome")).IsSet()) { return false; }
		if (!AddGraphInputTrigger(TEXT("StopMetronome")).IsSet()) { return false; }
		if (!AddGraphInputTrigger(TEXT("PauseMetronome")).IsSet()) { return false; }
		if (!AddGraphInputTrigger(TEXT("ContinueMetronome")).IsSet()) { return false; }

		Metasound::FNodeClassName ClassName = {Metasound::StandardNodes::Namespace, TEXT("Trigger Delay"), TEXT("")};
		FMetaSoundNodeHandle PlayTriggerDelay = SourceBuilder->AddNodeByClassName(ClassName, Result);
		if (!SetNodeInputDefault(PlayTriggerDelay, TEXT("Delay Time"), 0.0001f)) { return false; }
		FMetaSoundNodeHandle SeekTriggerDelay = SourceBuilder->AddNodeByClassName(ClassName, Result);
		if (!SetNodeInputDefault(SeekTriggerDelay, TEXT("Delay Time"), 0.0001f)) { return false; }
		
		FMetaSoundNodeHandle SeekTargetConverter = SourceBuilder->AddNodeByClassName(TimeMsToSeekTarget::GetClassName(), Result, TimeMsToSeekTarget::GetCurrentMajorVersion());
	
		FMetaSoundNodeHandle TransportNode = SourceBuilder->AddNodeByClassName(TriggerToTransportNode::GetClassName(), Result, TriggerToTransportNode::GetCurrentMajorVersion());
		FMetaSoundNodeHandle MetronomeNode = SourceBuilder->AddNodeByClassName(MetronomeNode::GetClassName(), Result, MetronomeNode::GetCurrentMajorVersion());
		FMetaSoundNodeHandle BeatSubdivision = SourceBuilder->AddNodeByClassName(MidiClockSubdivisionTriggerNode::GetClassName(), Result, MidiClockSubdivisionTriggerNode::GetCurrentMajorVersion());
		
		FMetaSoundNodeHandle BarSubdivision = SourceBuilder->AddNodeByClassName(MidiClockSubdivisionTriggerNode::GetClassName(), Result, MidiClockSubdivisionTriggerNode::GetCurrentMajorVersion());
		if (!SetNodeInputDefault(BarSubdivision, MidiClockSubdivisionTriggerNode::Inputs::GridSizeUnitsName, static_cast<int32>(EMidiClockSubdivisionQuantization::Bar))) { return false; }

		FMetaSoundNodeHandle OffsetBarSubdivision = SourceBuilder->AddNodeByClassName(MidiClockSubdivisionTriggerNode::GetClassName(), Result, MidiClockSubdivisionTriggerNode::GetCurrentMajorVersion());
		if (!SetNodeInputDefault(OffsetBarSubdivision, MidiClockSubdivisionTriggerNode::Inputs::GridSizeUnitsName, static_cast<int32>(EMidiClockSubdivisionQuantization::Bar))) { return false; }
		if (!SetNodeInputDefault(OffsetBarSubdivision, MidiClockSubdivisionTriggerNode::Inputs::OffsetUnitsName, static_cast<int32>(EMidiClockSubdivisionQuantization::Beat))) { return false; }
		if (!SetNodeInputDefault(OffsetBarSubdivision, MidiClockSubdivisionTriggerNode::Inputs::OffsetMultName, 1)) { return false; }

		ClassName = {Metasound::StandardNodes::Namespace, TEXT("Trigger Counter"), TEXT("")};
		FMetaSoundNodeHandle TriggerCounter = SourceBuilder->AddNodeByClassName(ClassName, Result);
		
		ClassName = { "TriggerAny", TEXT("Trigger Any (2)"), FName() };
		FMetaSoundNodeHandle TriggerAny = SourceBuilder->AddNodeByClassName(ClassName, Result);

		ClassName = {FName("Array"), TEXT("Get"), TEXT("Float:Array")};
		FMetaSoundNodeHandle GetPitch = SourceBuilder->AddNodeByClassName(ClassName, Result);
		TArray<float> Pitches;
		Pitches.Add(1000.0f);
		Pitches.Add(600.0f);
		if (!SetNodeInputDefault(GetPitch, TEXT("Array"), Pitches)) { return false; }
		
		ClassName = { Metasound::StandardNodes::Namespace, TEXT("Sine"), Metasound::StandardNodes::AudioVariant };
		FMetaSoundNodeHandle SineOsc = SourceBuilder->AddNodeByClassName(ClassName, Result);
		ClassName = { "AD Envelope", "AD Envelope", Metasound::GetMetasoundDataTypeName<Metasound::FAudioBuffer>() };
		FMetaSoundNodeHandle Envelope = SourceBuilder->AddNodeByClassName(ClassName, Result);
		if (!SetNodeInputDefault(Envelope, TEXT("Attack Time"), 0.0001f)) { return false; }
		if (!SetNodeInputDefault(Envelope, TEXT("Decay Time"), 0.1f)) { return false; }

		ClassName = { Metasound::StandardNodes::Namespace, TEXT("Multiply"), TEXT("Audio") };
		FMetaSoundNodeHandle EnvelopeMultiplier = SourceBuilder->AddNodeByClassName(ClassName, Result);

		ClassName = { Metasound::StandardNodes::Namespace, TEXT("Multiply"), TEXT("Audio by Float") };
		FMetaSoundNodeHandle GainMultiplier = SourceBuilder->AddNodeByClassName(ClassName, Result);

		SourceBuilder->AddGraphOutputNode(TEXT("MIDI Clock"), Metasound::GetMetasoundDataTypeName<HarmonixMetasound::FMidiClock>(), FMetasoundFrontendLiteral(), Result);

		// Now wire up the connections...

		// Inputs...
		if (!ConnectGraphInputToNodeInput(TEXT("PlayMetronome"), SeekTriggerDelay, TEXT("In"))) { return false; }
		if (!ConnectGraphInputToNodeInput(TEXT("PauseMetronome"), TransportNode, TEXT("Pause"))) { return false; }
		if (!ConnectGraphInputToNodeInput(TEXT("ContinueMetronome"), TransportNode, TEXT("Continue"))) { return false; }
		if (!ConnectGraphInputToNodeInput(TEXT("StopMetronome"), TransportNode, TEXT("Stop"))) { return false; }
		if (!ConnectGraphInputToNodeInput(TEXT("BeepGain"), GainMultiplier, TEXT("AdditionalOperands"))) { return false; }
		if (!ConnectGraphInputToNodeInput(TEXT("Tempo"), MetronomeNode, TEXT("Tempo"))) { return false; }
		if (!ConnectGraphInputToNodeInput(TEXT("SeekTarget"), SeekTargetConverter, TEXT("Time (Ms)"))) { return false; }

		// Interconnects...
		if (!ConnectNodes(SeekTriggerDelay, TEXT("Out"), PlayTriggerDelay, TEXT("In"))) { return false; }
		if (!ConnectNodes(SeekTriggerDelay, TEXT("Out"), TransportNode, TEXT("Trigger Seek"))) { return false; }
		if (!ConnectNodes(SeekTargetConverter, TEXT("Seek Target"), TransportNode, TEXT("Seek Target"))) { return false; }
		if (!ConnectNodes(PlayTriggerDelay, TEXT("Out"), TransportNode, TEXT("Play"))) { return false; }
		if (!ConnectNodes(TransportNode, TEXT("Transport"), MetronomeNode, TEXT("Transport"))) { return false; }
		if (!ConnectNodes(MetronomeNode, TEXT("MIDI Clock"), BeatSubdivision, TEXT("MIDI Clock"))) { return false; }
		if (!ConnectNodes(BeatSubdivision, TEXT("Trigger Out"), Envelope, TEXT("Trigger"))) { return false; }
		if (!ConnectNodes(Envelope, TEXT("Out Envelope"), EnvelopeMultiplier, TEXT("PrimaryOperand"))) { return false; }
		if (!ConnectNodes(MetronomeNode, TEXT("MIDI Clock"), BarSubdivision, TEXT("MIDI Clock"))) { return false; }
		if (!ConnectNodes(MetronomeNode, TEXT("MIDI Clock"), OffsetBarSubdivision, TEXT("MIDI Clock"))) { return false; }
		if (!ConnectNodes(BarSubdivision, TEXT("Trigger Out"), TriggerCounter, TEXT("Reset"))) { return false; }
		if (!ConnectNodes(OffsetBarSubdivision, TEXT("Trigger Out"), TriggerCounter, TEXT("In"))) { return false; }
		if (!ConnectNodes(TriggerCounter, TEXT("On Trigger"), TriggerAny, TEXT("In 0"))) { return false; }
		if (!ConnectNodes(TriggerCounter, TEXT("On Reset"), TriggerAny, TEXT("In 1"))) { return false; }
		if (!ConnectNodes(TriggerAny, TEXT("Out"), GetPitch, TEXT("Trigger"))) { return false; }
		if (!ConnectNodes(TriggerCounter, TEXT("Count"), GetPitch, TEXT("Index"))) { return false; }
		if (!ConnectNodes(GetPitch, TEXT("Element"), SineOsc, TEXT("Frequency"))) { return false; }
		if (!ConnectNodes(SineOsc, TEXT("Audio"), EnvelopeMultiplier, TEXT("AdditionalOperands"))) { return false; }
		if (!ConnectNodes(EnvelopeMultiplier, TEXT("Out"), GainMultiplier, TEXT("PrimaryOperand"))) { return false; }

		// Outputs... 
		if (!ConnectNodeOutputToGraphOutput(MetronomeNode, TEXT("MIDI Clock"), TEXT("MIDI Clock"))) { return false; }
		Out = SourceBuilder->FindNodeOutputByName(GainMultiplier, TEXT("Out"), Result);
		SourceBuilder->ConnectNodes(Out, AudioOutNodeInputs[0], Result);

		return Result == EMetaSoundBuilderResult::Succeeded; 
	}
	return false;
}

FMetaSoundBuilderNodeOutputHandle UHarmonixMusicEnvironmentMetronome::AddGraphInput(const FName& InputName, const float Value) const
{
	EMetaSoundBuilderResult Result;

	FMetasoundFrontendLiteral DefaultValue;
	DefaultValue.Set(Value);
	return SourceBuilder->AddGraphInputNode(InputName, Metasound::GetMetasoundDataTypeName<float>(), DefaultValue, Result);
}

FMetaSoundBuilderNodeOutputHandle UHarmonixMusicEnvironmentMetronome::AddGraphInputTrigger(const FName& InputName) const
{
	EMetaSoundBuilderResult Result;
	return SourceBuilder->AddGraphInputNode(InputName, Metasound::GetMetasoundDataTypeName<Metasound::FTrigger>(), FMetasoundFrontendLiteral(), Result);
}

bool UHarmonixMusicEnvironmentMetronome::SetNodeInputDefault(const FMetaSoundNodeHandle& Node, const FName& InputName, const int32 Value) const
{
	EMetaSoundBuilderResult Result;

	FMetaSoundBuilderNodeInputHandle In = SourceBuilder->FindNodeInputByName(Node, InputName, Result);
	if (Result == EMetaSoundBuilderResult::Failed) { return false; }
	FMetasoundFrontendLiteral IntLiteral;
	IntLiteral.Set(Value);
	SourceBuilder->SetNodeInputDefault(In, IntLiteral, Result);
	return Result == EMetaSoundBuilderResult::Succeeded;
}

bool UHarmonixMusicEnvironmentMetronome::SetNodeInputDefault(const FMetaSoundNodeHandle& Node, const FName& InputName, const float Value) const
{
	EMetaSoundBuilderResult Result;

	FMetaSoundBuilderNodeInputHandle In = SourceBuilder->FindNodeInputByName(Node, InputName, Result);
	if (Result == EMetaSoundBuilderResult::Failed) { return false; }
	FMetasoundFrontendLiteral FloatLiteral;
	FloatLiteral.Set(Value);
	SourceBuilder->SetNodeInputDefault(In, FloatLiteral, Result);
	return Result == EMetaSoundBuilderResult::Succeeded;
}

bool UHarmonixMusicEnvironmentMetronome::SetNodeInputDefault(const FMetaSoundNodeHandle& Node, const FName& InputName,
	const TArray<float>& Values) const
{
	EMetaSoundBuilderResult Result;

	FMetaSoundBuilderNodeInputHandle In = SourceBuilder->FindNodeInputByName(Node, InputName, Result);
	if (Result == EMetaSoundBuilderResult::Failed) { return false; }
	FMetasoundFrontendLiteral ArrayLiteral;
	ArrayLiteral.Set(Values);
	SourceBuilder->SetNodeInputDefault(In, ArrayLiteral, Result);
	return Result == EMetaSoundBuilderResult::Succeeded;
}

bool UHarmonixMusicEnvironmentMetronome::ConnectGraphInputToNodeInput(const FName& GraphInputName, const FMetaSoundNodeHandle& Node,
	const FName& NodeInputName) const
{
	EMetaSoundBuilderResult Result;

	FMetaSoundBuilderNodeInputHandle NodeIn = SourceBuilder->FindNodeInputByName(Node, NodeInputName, Result);
	if (Result == EMetaSoundBuilderResult::Failed) { return false; }
	SourceBuilder->ConnectNodeInputToGraphInput(GraphInputName, NodeIn, Result);
	return Result == EMetaSoundBuilderResult::Succeeded;
}

bool UHarmonixMusicEnvironmentMetronome::ConnectNodeOutputToGraphOutput(const FMetaSoundNodeHandle& Node, const FName& NodeOutputName,
	const FName& GraphOutputName) const
{
	EMetaSoundBuilderResult Result;

	FMetaSoundBuilderNodeOutputHandle NodeOut = SourceBuilder->FindNodeOutputByName(Node, NodeOutputName, Result);
	if (Result == EMetaSoundBuilderResult::Failed) { return false; }
	SourceBuilder->ConnectNodeOutputToGraphOutput(GraphOutputName, NodeOut, Result);
	return Result == EMetaSoundBuilderResult::Succeeded;
}

bool UHarmonixMusicEnvironmentMetronome::ConnectNodes(const FMetaSoundNodeHandle& SourceNode, const FName& OutName,
                                                      const FMetaSoundNodeHandle& DestinationNode, const FName& InName) const
{
	EMetaSoundBuilderResult Result;

	FMetaSoundBuilderNodeOutputHandle Out = SourceBuilder->FindNodeOutputByName(SourceNode, OutName, Result);
	if (Result == EMetaSoundBuilderResult::Failed) { return false; }
	FMetaSoundBuilderNodeInputHandle In = SourceBuilder->FindNodeInputByName(DestinationNode, InName, Result);
	if (Result == EMetaSoundBuilderResult::Failed) { return false; }
	SourceBuilder->ConnectNodes(Out, In, Result);
	return Result == EMetaSoundBuilderResult::Succeeded;
}
