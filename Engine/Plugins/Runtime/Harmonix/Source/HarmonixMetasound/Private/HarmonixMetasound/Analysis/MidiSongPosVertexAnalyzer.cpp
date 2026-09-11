// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/Analysis/MidiSongPosVertexAnalyzer.h"

#include "HarmonixMetasound/DataTypes/MidiClock.h"

#include "HarmonixMidi/BarMap.h"

#include "Misc/TVariant.h"
#include "Templates/Overload.h"

REGISTER_METASOUND_DATATYPE(HarmonixMetasound::Analysis::FMidiClockSongPosition, "MIDIClockSongPosition")

namespace HarmonixMetasound::Analysis
{

	const Metasound::Frontend::FAnalyzerOutput FMidiSongPosVertexAnalyzer::SongPosition = { "MidiClockSongPosition", Metasound::GetMetasoundDataTypeName<FMidiClockSongPosition>() };
	
	const TArray<Metasound::Frontend::FAnalyzerOutput>& FMidiSongPosVertexAnalyzer::FFactory::GetAnalyzerOutputs() const
	{
		static const TArray<Metasound::Frontend::FAnalyzerOutput> Outputs
		{
			SongPosition,
		};
		return Outputs;
	}

	const FName& FMidiSongPosVertexAnalyzer::GetAnalyzerName()
	{
		static const FName Name = "Harmonix.SmoothingMusicClock";
		return Name;
	}

	const FName& FMidiSongPosVertexAnalyzer::GetDataType()
	{
		return Metasound::GetMetasoundDataTypeName<FMidiClock>();
	}

	FMidiSongPosVertexAnalyzer::FMidiSongPosVertexAnalyzer(const Metasound::Frontend::FCreateAnalyzerParams& InParams)
		: FVertexAnalyzerBase(InParams.AnalyzerAddress, InParams.VertexDataReference)
		, LastMidiClockSongPos(FMidiClockSongPositionWriteRef::CreateNew())
		, SampleRate(InParams.OperatorSettings.GetSampleRate())
		, BlockSize(InParams.OperatorSettings.GetNumFramesPerBlock())
	{
		BindOutputData<FMidiClockSongPosition>(SongPosition.Name, InParams.OperatorSettings, LastMidiClockSongPos);
		History = UMidiClockUpdateSubsystem::GetOrCreateClockHistory(InParams.AnalyzerAddress);
		History->SampleRate = SampleRate;
	}

	FMidiSongPosVertexAnalyzer::~FMidiSongPosVertexAnalyzer()
	{
		History = nullptr;
	}

	void FMidiSongPosVertexAnalyzer::Execute()
	{
		using namespace HarmonixMetasound::MidiClockMessageTypes;

		const FMidiClock& Clock = GetVertexData<FMidiClock>();
		CurrentSongMapEvaluator = &Clock.GetSongMapEvaluator();

		TSharedPtr<const FSongMapChain> MapChain = History->GetLatestMapsForProducer();

		if (!MapChain->SongMaps || Clock.GetSongMapsChangedInBlock() ||
			(LastClock.IsValid() && LastClock != Clock.AsWeak()) ||
			Clock.GetFirstTickInLoop() != MapChain->FirstTickInLoop ||
			Clock.GetLoopLengthTicks() != MapChain->LoopLengthTicks)
		{
			// Copy the song maps out of the clock's evaluator.
			TSharedPtr<FSongMaps> Maps = MakeShared<FSongMaps>(*CurrentSongMapEvaluator);
			// Now update the maps in the history system...
			// (Note: This is the only "sync point" between the rendering thread (this thread)
			// and the game thread. Any game thread system that looks at the clock history AND 
			// needs to use the song maps will lock those maps while using the song maps. If 
			// we need to make this update lock free in the future there are a few paths we 
			// could follow.)
			History->UpdateMaps(Maps, Clock.GetFirstTickInLoop(), Clock.GetLoopLengthTicks());
		}

		LastClock = Clock.AsWeak();

		LastMidiClockSongPos->CurrentSpeed = Clock.GetSpeedAtEndOfBlock();
		LastMidiClockSongPos->CurrentTransportState = Clock.GetTransportStateAtStartOfBlock();

		float QuarterNotesPerSecond = Clock.GetTempoAtStartOfBlock() / 60.0f;
		float FramesPerQuarterNote = SampleRate / QuarterNotesPerSecond;
		CurrentFramesPerTick = FramesPerQuarterNote / CurrentSongMapEvaluator->GetTicksPerQuarterNote();

		const FMidiClockEvents& Events = Clock.GetMidiClockEventsInBlock();

		int32 CurrentBlockFrameIndex = -1;
		int32 BlockFrameAdvance = 0;
		for (const FMidiClockEvent& Event : Events)
		{
			if (Event.BlockFrameIndex != CurrentBlockFrameIndex)
			{
				CurrentBlockFrameIndex = Event.BlockFrameIndex;
				BlockFrameAdvance = 0;
			}

			const bool bWriteIntoHistory = Visit(UE::Overload(
				[&](const FAdvance& Msg)             { return ProcessAdvance(Msg, Event, BlockFrameAdvance); },
				[&](const FTempoChange& Msg)         { return ProcessTempoChange(Msg, Event, BlockFrameAdvance); },
				[&](const FTimeSignatureChange& Msg) { return ProcessTimeSignatureChange(Msg, Event, BlockFrameAdvance); },
				[&](const FSpeedChange& Msg)         { return ProcessSpeedChange(Msg, Event, BlockFrameAdvance); },
				[&](const FTransportChange& Msg)     { return ProcessTransportChange(Msg, Event, BlockFrameAdvance); },
				[&](const FLoop& Msg)                { return ProcessLoop(Msg, Event, BlockFrameAdvance); },
				[&](const FSeek& Msg)                { return ProcessSeek(Msg, Event, BlockFrameAdvance); }
			), Event.Msg);

			// The handlers above read this as "was the previous position a seek or loop", so update it now, afterwards.
			LastPosWasSeekOrLoop = Event.Msg.IsType<FSeek>() || Event.Msg.IsType<FLoop>();

			if (bWriteIntoHistory)
			{
				FMidiClockSongPositionHistory::FScopedItemWriteRef Slot = History->Positions.GetNextAtomicWriteSlot();
				*Slot = *LastMidiClockSongPos.Get();
			}
		}
		SampleCount += BlockSize;
	}

	bool FMidiSongPosVertexAnalyzer::ProcessAdvance(const MidiClockMessageTypes::FAdvance& Msg, const FMidiClockEvent& Event, int32& InOutBlockFrameAdvance)
	{
		// We need to know the END of this block of ticks because if the next thing we see is a loop or a seek
		// we need to insert a song position representing where we got to BEFORE we looped/seeked.
		LastAdvanceUpToTick = Msg.FirstTickToProcess + Msg.NumberOfTicksToProcess;

		const bool bIsNewTick = (Msg.FirstTickToProcess != LastTickProcessed);
		
		// If equal there must have been an advance, seek, loop, tempo, time signature, etc. change already processed
		// that caused us to post a MidiSongPos for this tick.
		if (bIsNewTick)
		{
			LastTickProcessed = Msg.FirstTickToProcess;
			LastTempoMapTickProcessed = Msg.TempoMapTick;
			LastMidiClockSongPos->UpToTick = LastTickProcessed;
			LastMidiClockSongPos->TempoMapTick = LastTempoMapTickProcessed;
			LastMidiClockSongPos->SampleCount = SampleCount + Event.BlockFrameIndex + InOutBlockFrameAdvance;
			LastMidiClockSongPos->MarkerType = (LastPosWasSeekOrLoop) ? FMidiClockSongPosition::EMarkerType::FirstPositionAfterSeekLoop : FMidiClockSongPosition::EMarkerType::None;
		}

		InOutBlockFrameAdvance += FMath::FloorToInt32(Msg.NumberOfTicksToProcess * CurrentFramesPerTick);
		return bIsNewTick;
	}

	bool FMidiSongPosVertexAnalyzer::ProcessTempoChange(const MidiClockMessageTypes::FTempoChange& Msg, const FMidiClockEvent& Event, int32 BlockFrameAdvance)
	{
		float QuarterNotesPerSecond = Msg.Tempo / 60.0f;
		float FramesPerQuarterNote = SampleRate / QuarterNotesPerSecond;
		CurrentFramesPerTick = FramesPerQuarterNote / CurrentSongMapEvaluator->GetTicksPerQuarterNote();

		// if equal there must have been an advance, seek, loop, tempo, time signature, etc. change already processed
		// that caused us to post a MidiSongPos for this tick.
		if (Msg.Tick != LastTickProcessed)
		{
			LastTickProcessed = Msg.Tick;
			LastTempoMapTickProcessed = Msg.TempoMapTick;
			LastMidiClockSongPos->UpToTick = LastTickProcessed;
			LastMidiClockSongPos->TempoMapTick = LastTempoMapTickProcessed;
			LastMidiClockSongPos->SampleCount = SampleCount + Event.BlockFrameIndex + BlockFrameAdvance;
			LastMidiClockSongPos->MarkerType = (LastPosWasSeekOrLoop) ? FMidiClockSongPosition::EMarkerType::FirstPositionAfterSeekLoop : FMidiClockSongPosition::EMarkerType::None;
			return true;
		}

		return false;
	}

	bool FMidiSongPosVertexAnalyzer::ProcessTimeSignatureChange(const MidiClockMessageTypes::FTimeSignatureChange& Msg, const FMidiClockEvent& Event, int32 BlockFrameAdvance)
	{
		// if equal there must have been an advance, seek, loop, tempo, time signature, etc. change already processed
		// that caused us to post a MidiSongPos for this tick.
		if (Msg.Tick != LastTickProcessed)
		{
			LastTickProcessed = Msg.Tick;
			LastTempoMapTickProcessed = Msg.TempoMapTick;
			LastMidiClockSongPos->UpToTick = LastTickProcessed;
			LastMidiClockSongPos->TempoMapTick = LastTempoMapTickProcessed;
			LastMidiClockSongPos->SampleCount = SampleCount + Event.BlockFrameIndex + BlockFrameAdvance;
			LastMidiClockSongPos->MarkerType = (LastPosWasSeekOrLoop) ? FMidiClockSongPosition::EMarkerType::FirstPositionAfterSeekLoop : FMidiClockSongPosition::EMarkerType::None;
			return true;
		}
		return false;
	}

	bool FMidiSongPosVertexAnalyzer::ProcessSpeedChange(const MidiClockMessageTypes::FSpeedChange& Msg, const FMidiClockEvent& Event, int32 BlockFrameAdvance)
	{
		LastMidiClockSongPos->CurrentSpeed = Msg.Speed;
		if (LastTickProcessed != -1)
		{
			LastMidiClockSongPos->SampleCount = SampleCount + Event.BlockFrameIndex + BlockFrameAdvance;
			LastMidiClockSongPos->MarkerType = (LastPosWasSeekOrLoop) ? FMidiClockSongPosition::EMarkerType::FirstPositionAfterSeekLoop : FMidiClockSongPosition::EMarkerType::None;
			LastMidiClockSongPos->UpToTick = LastTickProcessed;
			LastMidiClockSongPos->TempoMapTick = LastTempoMapTickProcessed;
			return true;
		}
		return false;
	}

	bool FMidiSongPosVertexAnalyzer::ProcessTransportChange(const MidiClockMessageTypes::FTransportChange& Msg, const FMidiClockEvent& Event, int32 BlockFrameAdvance)
	{
		LastMidiClockSongPos->CurrentTransportState = Msg.TransportState;
		if (LastTickProcessed != -1)
		{
			LastMidiClockSongPos->SampleCount = SampleCount + Event.BlockFrameIndex + BlockFrameAdvance;
			LastMidiClockSongPos->MarkerType = (LastPosWasSeekOrLoop) ? FMidiClockSongPosition::EMarkerType::FirstPositionAfterSeekLoop : FMidiClockSongPosition::EMarkerType::None;
			LastMidiClockSongPos->UpToTick = LastTickProcessed;
			LastMidiClockSongPos->TempoMapTick = LastTempoMapTickProcessed;
			return true;
		}
		return false;
	}

	bool FMidiSongPosVertexAnalyzer::ProcessLoop(const MidiClockMessageTypes::FLoop& Msg, const FMidiClockEvent& Event, int32 BlockFrameAdvance)
	{
		// We need to insert a song position for where we got to BEFORE this loop back...
		if (LastAdvanceUpToTick != -1)
		{
			LastTempoMapTickProcessed = Msg.TempoMapTick;
			LastMidiClockSongPos->UpToTick = LastAdvanceUpToTick;
			LastMidiClockSongPos->TempoMapTick = LastTempoMapTickProcessed;
			LastMidiClockSongPos->SampleCount = SampleCount + Event.BlockFrameIndex + BlockFrameAdvance;
			LastMidiClockSongPos->MarkerType = FMidiClockSongPosition::EMarkerType::LastPositionBeforeSeekLoop;
			LastAdvanceUpToTick = -1;
			return true;
		}
		return false;
	}

	bool FMidiSongPosVertexAnalyzer::ProcessSeek(const MidiClockMessageTypes::FSeek& Msg, const FMidiClockEvent& Event, int32 BlockFrameAdvance)
	{
		// We need to insert a song position for where we got to BEFORE this seek...
		if (LastAdvanceUpToTick != -1)
		{
			LastTempoMapTickProcessed = Msg.TempoMapTick;
			LastMidiClockSongPos->UpToTick = LastAdvanceUpToTick;
			LastMidiClockSongPos->TempoMapTick = LastTempoMapTickProcessed;
			LastMidiClockSongPos->SampleCount = SampleCount + Event.BlockFrameIndex + BlockFrameAdvance;
			LastMidiClockSongPos->MarkerType = FMidiClockSongPosition::EMarkerType::LastPositionBeforeSeekLoop;
			LastAdvanceUpToTick = -1;
			return true;
		}
		return false;
	}
}
