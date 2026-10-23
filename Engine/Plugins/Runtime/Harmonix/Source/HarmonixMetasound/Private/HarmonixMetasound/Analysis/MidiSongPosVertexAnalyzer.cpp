// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/Analysis/MidiSongPosVertexAnalyzer.h"

#include "HarmonixMetasound/DataTypes/MidiClock.h"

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
		// Everything downstream converts sample counts to seconds by dividing by this.
		check(SampleRate > 0.0f);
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

			// Anchors hold TempoMapTick, which means something else under new maps, so no lerp may cross here.
			// TODO anchor-only - store song-space positions on anchors, so a map change cannot reinterpret old ones.
			bNextAnchorDiscontinuous = true;
			bForceAnchorHere = true;
		}

		LastClock = Clock.AsWeak();

		LastMidiClockSongPos->CurrentSpeed = Clock.GetSpeedAtEndOfBlock();
		LastMidiClockSongPos->CurrentTransportState = Clock.GetTransportStateAtStartOfBlock();
		// Attaching to a clock already running, take its state once; transport messages keep it after that.
		// Not every block: a change on frame 0 already shows as the block's start state.
		if (LastTransportState == EMusicPlayerTransportState::Invalid)
		{
			LastTransportState = Clock.GetTransportStateAtStartOfBlock();
		}
#if WITH_MUSIC_CLOCK_HISTORY_DEBUG
		LastMidiClockSongPos->DebugTempo = Clock.GetTempoAtStartOfBlock();
#endif

		float QuarterNotesPerSecond = Clock.GetTempoAtStartOfBlock() / 60.0f;
		float FramesPerQuarterNote = SampleRate / QuarterNotesPerSecond;
		CurrentFramesPerTick = FramesPerQuarterNote / CurrentSongMapEvaluator->GetTicksPerQuarterNote();

		double Timestamp = FPlatformTime::Seconds();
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
				const bool bLastInBlock = (&Event == &Events.Last());

				// One stamp per block, but entries sit at different sample positions.
				// SampleCount here is the block base, so the offset is exact.
				const double EntryStamp = Timestamp
					+ static_cast<double>(LastMidiClockSongPos->SampleCount - SampleCount) / History->SampleRate;

#if WITH_MUSIC_CLOCK_HISTORY_DEBUG
				LastMidiClockSongPos->bDebugEndBlock = bLastInBlock;
				LastMidiClockSongPos->DebugPlatformTime = Timestamp;
				LastMidiClockSongPos->DebugEntryStamp = EntryStamp;
				LastMidiClockSongPos->DebugAnchorSeedTime = 0;
#endif
				LastMidiClockSongPos->AnchorPlatformTime = 0;
				LastMidiClockSongPos->bDiscontinuous = false;

				// Drift of audio time against the wall clock, accumulated end of block to end of block.
				// Restarts at zero when there is no previous, or the ring wrapped.
				double ThisResidue = 0.0;
				if (bLastInBlock)
				{
					if (const auto* Prev = History->GetIfValid(PreviousEndBlockPos))
					{
						const double DeltaSampleTime = static_cast<double>(LastMidiClockSongPos->SampleCount - Prev->SampleCount) / History->SampleRate;
						ThisResidue = LastEndBlockResidue + DeltaSampleTime - (EntryStamp - PreviousEndBlockStamp);
					}
					LastEndBlockResidue = ThisResidue;
				}

				// Where this entry will land, so an anchor can name itself before it is written.
				const FBufferPosition ThisPos = History->Positions.GetNextWritePosition();

				if (LastMidiClockSongPos->MarkerType == FMidiClockSongPosition::EMarkerType::LastPositionBeforeSeekLoop)
				{
					// Last entry of the old timeline: cancel the window, and arm the NEXT entry to anchor.
					// The else defers it, so this entry cannot take the discontinuity.
					bForceAnchorHere = true;
				}
				else if (bForceAnchorHere)
				{
					// A forced anchor cuts the window short. Dropping its best keeps the seed, which is settled;
					// not calling FinishCurrentAnchor is the mechanism.
					BeginAnchor(ThisPos, EntryStamp, SeedAnchorTime(LastMidiClockSongPos->SampleCount, EntryStamp));
					bForceAnchorHere = false;

					if (bLastInBlock)
					{
						OfferObservation(LastMidiClockSongPos->SampleCount, EntryStamp, ThisResidue);
					}
					else
					{
						// Residue is drift since the last anchor, and a mid block entry never joins that chain.
						// Restart it: the next end of block accumulates from zero.
						PreviousEndBlockPos = {};
					}
				}
				else if (bLastInBlock)
				{
					if (LastAnchorPlatformTime < 0.0 || EntryStamp - LastAnchorPlatformTime > AnchorWindowSeconds)
					{
						// No window open, or this point is past the end of it.
						FinishCurrentAnchor();
						BeginAnchor(ThisPos, EntryStamp, SeedAnchorTime(LastMidiClockSongPos->SampleCount, EntryStamp));
					}
					OfferObservation(LastMidiClockSongPos->SampleCount, EntryStamp, ThisResidue);
				}

				if (bLastInBlock)
				{
					PreviousEndBlockPos = ThisPos;
					PreviousEndBlockStamp = EntryStamp;
				}
				{
					FMidiClockSongPositionHistory::FScopedItemWriteRef Slot = History->Positions.GetNextAtomicWriteSlot();
					*Slot = *LastMidiClockSongPos.Get();
				}
			}
		}
		SampleCount += BlockSize;
	}

	void FMidiSongPosVertexAnalyzer::BeginAnchor(const FBufferPosition& Position, double EntryStamp, double InitialAnchorTime)
	{
		LastMidiClockSongPos->AnchorPlatformTime = InitialAnchorTime;
#if WITH_MUSIC_CLOCK_HISTORY_DEBUG
		LastMidiClockSongPos->DebugAnchorSeedTime = InitialAnchorTime;
#endif
		LastMidiClockSongPos->bDiscontinuous = bNextAnchorDiscontinuous;
		bNextAnchorDiscontinuous = false;

		CurrentAnchorPos = Position;
		LastAnchorPlatformTime = EntryStamp;
		// Nothing from the window just closed may carry over: Residue is cumulative,
		// so the two windows' values are points on different curves and cannot be compared.
		bHaveBestObservation = false;
	}

	double FMidiSongPosVertexAnalyzer::SeedAnchorTime(Metasound::FSampleCount AnchorSampleCount, double EntryStamp) const
	{
		// A discontinuity puts the previous anchor on another timeline,
		// so there is nothing to extrapolate from and this entry's own observation is all we have.
		if (bNextAnchorDiscontinuous)
		{
			return EntryStamp;
		}
		const auto* PrevAnchor = History->GetIfValid(CurrentAnchorPos);
		if (PrevAnchor == nullptr)
		{
			return EntryStamp;
		}
		const double DeltaSeconds = static_cast<double>(AnchorSampleCount - PrevAnchor->SampleCount) / History->SampleRate;
		const double Seed = PrevAnchor->AnchorPlatformTime + DeltaSeconds;
		if (Seed - EntryStamp > MaxSeedAfterStampSeconds || EntryStamp - Seed > MaxSeedBeforeStampSeconds)
		{
			return EntryStamp;
		}
		return Seed;
	}

	void FMidiSongPosVertexAnalyzer::OfferObservation(Metasound::FSampleCount InSampleCount, double EntryStamp, double Residue)
	{
		// Max Residue is the least delayed observation, scheduling jitter only ever pushing a stamp later.
		// Valid only within one window, which BeginAnchor enforces.
		if (bHaveBestObservation && Residue <= BestObservationResidue)
		{
			return;
		}
		BestObservationSampleCount = InSampleCount;
		BestObservationStamp = EntryStamp;
		BestObservationResidue = Residue;
		bHaveBestObservation = true;
	}

	void FMidiSongPosVertexAnalyzer::FinishCurrentAnchor()
	{
		if (!bHaveBestObservation)
		{
			// Nothing to land, so the anchor keeps its seed. Every anchor is followed by an end-of-block within its own
			// block, so this is a guard rather than a real case.
			return;
		}
		bHaveBestObservation = false;
		if (auto* Anchor = History->GetIfValid(CurrentAnchorPos))
		{
			// Back project the observation onto the anchor's own sample position. No speed term:
			// sample count advances at SampleRate per real second.
			const double DeltaSeconds = static_cast<double>(BestObservationSampleCount - Anchor->SampleCount) / History->SampleRate;

			// Written in place, not through std::atomic_ref: an aligned double stores atomically on our targets.
			// A reader racing this sees either the seed or this value, 0.17ms apart.
			// TODO anchor-only - publish a new anchor instead of amending a published one and the race goes.
			Anchor->AnchorPlatformTime = BestObservationStamp - DeltaSeconds;
		}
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
#if WITH_MUSIC_CLOCK_HISTORY_DEBUG
		LastMidiClockSongPos->DebugTempo = Msg.Tempo;
#endif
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

	// BlockFrameAdvance already counts the last advance's frames, so the tick must too.
	// LastTickProcessed is where that advance started, and LastTempoMapTickProcessed pairs with it.
	void FMidiSongPosVertexAnalyzer::StampTicksAfterAdvance()
	{
		const int32 UpToTick = (LastAdvanceUpToTick != -1) ? LastAdvanceUpToTick : LastTickProcessed;
		LastMidiClockSongPos->TempoMapTick = LastTempoMapTickProcessed + (UpToTick - LastTickProcessed);
		LastMidiClockSongPos->UpToTick = UpToTick;
	}

	bool FMidiSongPosVertexAnalyzer::ProcessSpeedChange(const MidiClockMessageTypes::FSpeedChange& Msg, const FMidiClockEvent& Event, int32 BlockFrameAdvance)
	{
		LastMidiClockSongPos->CurrentSpeed = Msg.Speed;
		if (LastTickProcessed != -1)
		{
			// Anchor the rate change itself so no lerp spans the knee.
			bForceAnchorHere = true;
			LastMidiClockSongPos->SampleCount = SampleCount + Event.BlockFrameIndex + BlockFrameAdvance;
			LastMidiClockSongPos->MarkerType = (LastPosWasSeekOrLoop) ? FMidiClockSongPosition::EMarkerType::FirstPositionAfterSeekLoop : FMidiClockSongPosition::EMarkerType::None;
			StampTicksAfterAdvance();
			return true;
		}
		return false;
	}

	bool FMidiSongPosVertexAnalyzer::ProcessTransportChange(const MidiClockMessageTypes::FTransportChange& Msg, const FMidiClockEvent& Event, int32 BlockFrameAdvance)
	{
		// Song time only advances while Playing or Continuing, so a change in that bends it like a speed change.
		const bool bWasAdvancing = IsTransportAdvancing(LastTransportState);
		const bool bIsAdvancing = IsTransportAdvancing(Msg.TransportState);
		LastTransportState = Msg.TransportState;

		// A fresh start replays the timeline, so no earlier anchor belongs to it.
		if (Msg.TransportState == EMusicPlayerTransportState::Starting)
		{
			bNextAnchorDiscontinuous = true;
		}

		LastMidiClockSongPos->CurrentTransportState = Msg.TransportState;
		if (LastTickProcessed != -1)
		{
			if (bWasAdvancing != bIsAdvancing)
			{
				// Anchor the transition so no lerp spans it.
				bForceAnchorHere = true;
			}
			LastMidiClockSongPos->SampleCount = SampleCount + Event.BlockFrameIndex + BlockFrameAdvance;
			LastMidiClockSongPos->MarkerType = (LastPosWasSeekOrLoop) ? FMidiClockSongPosition::EMarkerType::FirstPositionAfterSeekLoop : FMidiClockSongPosition::EMarkerType::None;
			StampTicksAfterAdvance();
			return true;
		}
		return false;
	}

	bool FMidiSongPosVertexAnalyzer::ProcessLoop(const MidiClockMessageTypes::FLoop& Msg, const FMidiClockEvent& Event, int32 BlockFrameAdvance)
	{
		return ProcessSeekOrLoop(Msg.TempoMapTick, Event, BlockFrameAdvance);
	}

	// Insert the position we had reached before the jump, so both ticks are the pre-jump pair.
	// LastTempoMapTickProcessed then moves to the destination for the entries that follow.
	bool FMidiSongPosVertexAnalyzer::ProcessSeekOrLoop(int32 DestinationTempoMapTick, const FMidiClockEvent& Event, int32 BlockFrameAdvance)
	{
		bNextAnchorDiscontinuous = true;
		if (LastAdvanceUpToTick != -1)
		{
			LastMidiClockSongPos->UpToTick = LastAdvanceUpToTick;
			LastMidiClockSongPos->TempoMapTick = LastTempoMapTickProcessed + (LastAdvanceUpToTick - LastTickProcessed);
			// TODO - LastTickProcessed stays pre-jump here, so a speed or transport change before the next advance
			// stamps it beside this destination TempoMapTick. Carry the destination's local tick too; moving
			// LastTickProcessed instead would make the next advance look like a repeat and drop its entry.
			LastTempoMapTickProcessed = DestinationTempoMapTick;
			LastMidiClockSongPos->SampleCount = SampleCount + Event.BlockFrameIndex + BlockFrameAdvance;
			LastMidiClockSongPos->MarkerType = FMidiClockSongPosition::EMarkerType::LastPositionBeforeSeekLoop;
			LastAdvanceUpToTick = -1;
			return true;
		}

		// No entry to mark, so arm the anchor from here. Execute does it off the marker when there is one.
		bForceAnchorHere = true;
		return false;
	}

	bool FMidiSongPosVertexAnalyzer::ProcessSeek(const MidiClockMessageTypes::FSeek& Msg, const FMidiClockEvent& Event, int32 BlockFrameAdvance)
	{
		return ProcessSeekOrLoop(Msg.TempoMapTick, Event, BlockFrameAdvance);
	}
}
