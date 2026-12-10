// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "MetasoundSampleCounter.h"
#include "HarmonixMidi/MidiSongPos.h"
#include "HarmonixMidi/SongMaps.h"
#include "HarmonixMetasound/Analysis/SpmcAnalysisResultQueue.h"
#include "HarmonixMetasound/DataTypes/MusicTransport.h"
#include "Misc/Optional.h"
#include <atomic>

// Set to 0 to compile out the clock history debug logging: CSV capture, the LogHistory CVar, the driver hook,
// and the per entry fields. Lives here because those fields do.
#define WITH_MUSIC_CLOCK_HISTORY_DEBUG 0

namespace HarmonixMetasound::Analysis
{
	// Seeks and loops a clock has made so far.
	struct FJumpCounts
	{
		uint32 Seek {0};
		uint32 Loop {0};
	};

	struct FMidiClockSongPosition
	{
		Metasound::FSampleCount SampleCount {0};
		int32 UpToTick;
		int32 TempoMapTick;
		float CurrentSpeed {1.0f};
		EMusicPlayerTransportState CurrentTransportState {EMusicPlayerTransportState::Invalid};
#if WITH_MUSIC_CLOCK_HISTORY_DEBUG
		// True for the final entry of an audio block. Read only by the history debug logging,
		// which groups residue by block, so it goes when that logging does.
		bool bDebugEndBlock {false};
		// The raw block stamp, uncorrected. Debug only: the analyzer corrects it per entry,
		// so this exists to plot the old estimator beside the new one.
		double DebugPlatformTime {0};
		// Tempo in BPM. A tempo change forces no anchor, song seconds being tempo independent;
		// recorded so that can be checked rather than assumed.
		float DebugTempo {0};
		// DebugPlatformTime moved to where this entry sits in its block. Anchors are computed with this,
		// so the debug tooling needs it to explain an anchor's time.
		double DebugEntryStamp {0};
#endif
		// Non zero marks an anchor: the back projected platform time for this entry's exact SampleCount.
		// Seeded from the previous anchor, then replaced once.
		double AnchorPlatformTime {0};
		// Anchors only. True when the anchor before this one must not be lerped with it.
		bool bDiscontinuous {false};
		// Seeks and loops so far, counting up at the first position after each one.
		FJumpCounts JumpCounts;
#if WITH_MUSIC_CLOCK_HISTORY_DEBUG
		// Anchors only. AnchorPlatformTime as first seeded, so the size of the one correction step is measurable.
		// Goes with the logging.
		double DebugAnchorSeedTime {0};
#endif

		bool IsAnchor() const { return AnchorPlatformTime != 0; }
	};

	struct FSongMapChain : TSharedFromThis<FSongMapChain>
	{
		FSongMapChain() {}
		FSongMapChain(TSharedPtr<const ISongMapEvaluator>& InMaps, int32 InFirstTickInLoop, int32 InLoopLengthTicks)
			: SongMaps(InMaps)
			, FirstTickInLoop(InFirstTickInLoop)
			, LoopLengthTicks(InLoopLengthTicks)
		{}

		TSharedPtr<const ISongMapEvaluator> SongMaps;
		int32 FirstTickInLoop {-1};
		int32 LoopLengthTicks {0};

		TSharedPtr<FSongMapChain> GetLatest()
		{
			FSongMapChain* Latest = this;
			while (Latest->NewSongMapsPtr.load() != nullptr)
			{
				Latest = Latest->NewSongMapsPtr;
			}
			return Latest->AsShared();
		}

		void Update(TSharedPtr<const ISongMapEvaluator>& InMaps, int32 InFirstTickInLoop, int32 InLoopLengthTicks)
		{
			FSongMapChain* Latest = this;
			while (Latest->NewSongMapsPtr.load() != nullptr)
			{
				Latest = Latest->NewSongMapsPtr;
			}
			Latest->NewSongMaps = MakeShared<FSongMapChain>(InMaps, InFirstTickInLoop, InLoopLengthTicks);
			Latest->NewSongMapsPtr = Latest->NewSongMaps.Get();
		}

		bool IsLatest() const
		{
			return NewSongMapsPtr.load() == nullptr;
		}

	private:
		std::atomic<FSongMapChain*> NewSongMapsPtr = nullptr;
		TSharedPtr<FSongMapChain> NewSongMaps;
	};

	// Declare aliases IN the namespace...
	DECLARE_METASOUND_DATA_REFERENCE_ALIAS_TYPES(FMidiClockSongPosition, FMidiClockSongPositionTypeInfo, FMidiClockSongPositionReadRef, FMidiClockSongPositionWriteRef)

	// The clock advances in Continuing as well as Playing, the way FMidiClock::Advance reads it.
	inline bool IsTransportAdvancing(EMusicPlayerTransportState State)
	{
		return State == EMusicPlayerTransportState::Playing || State == EMusicPlayerTransportState::Continuing;
	}

	// Song time from the clock history, plus the tick shift in force at the anchor it came from.
	struct FAnchoredSongTime
	{
		// Takes the tick shift in force at the anchor the seconds were worked out from.
		FAnchoredSongTime(double InTempoMapSeconds, const FMidiClockSongPosition& From)
			: TempoMapSeconds(InTempoMapSeconds)
			, TickShift((float)(From.UpToTick - From.TempoMapTick))
			, JumpCounts(From.JumpCounts)
			, Speed(From.CurrentSpeed)
			, TransportState(From.CurrentTransportState)
		{}

		// Seconds on TempoMapTick, so it carries no tick shift. Runs past a loop's end when projected beyond the
		// last anchor before it.
		double TempoMapSeconds {0.0};
		// UpToTick minus TempoMapTick at that anchor: how far a driven clock's own tick sits from its driver's,
		// from an offset node, a local speed, or its own loop wrapping. Holds up to the next anchor.
		float TickShift {0.0f};
		// That anchor's counts, so a consumer sees a seek or loop when its own lookup crosses one.
		FJumpCounts JumpCounts;
		// The playback speed at that anchor.
		float Speed {1.0f};
		// That anchor's transport. A change in whether it advances forces an anchor, so this holds up to the next.
		EMusicPlayerTransportState TransportState {EMusicPlayerTransportState::Invalid};

		// Decided per anchor, so a change in the shift lands with the anchor that saw it.
		bool IsTickShifted(int32 LoopLengthTicks) const
		{
			return TickShift != 0.0f && LoopLengthTicks <= 0;
		}

		// The clock's own tick, unwrapped: a projection runs past its loop end until the next anchor. A self-clocked
		// clock's is its TempoMapTick, and a driven one's sits TickShift from its driver's. Position and loop pass
		// both wrap this, so they wrap together.
		float LocalTick(const ISongMapEvaluator& Maps) const
		{
			return Maps.SecondsToTick(TempoMapSeconds) + TickShift;
		}

		// Loops so far, plus any a projection ran past before the count reached it, so it changes on the frame
		// the position wraps rather than up to a block later.
		uint32 LoopPass(const ISongMapEvaluator& Maps, int32 FirstTickInLoop, int32 LoopLengthTicks) const
		{
			if (LoopLengthTicks <= 0)
			{
				return JumpCounts.Loop;
			}
			const float TicksIntoLoop = LocalTick(Maps) - FirstTickInLoop;
			if (TicksIntoLoop < LoopLengthTicks)
			{
				return JumpCounts.Loop;
			}
			return JumpCounts.Loop + FMath::FloorToInt32(TicksIntoLoop / LoopLengthTicks);
		}
	};

	struct FMidiClockSongPositionHistory
	{
		using FPositionQueue = FSpmcAnalysisResultQueue<FMidiClockSongPosition>;
		using FScopedItemWriteRef = FPositionQueue::FScopedItemWriteRef;
		using FScopedItemPeekRef = FPositionQueue::FScopedItemPeekRef;
		using FReadCursor = FPositionQueue::FReadCursor;

		FMidiClockSongPositionHistory(int32 NumItems)
			: Positions(NumItems)
			, SongMapChain(MakeShared<FSongMapChain>())
		{}

		// TODO anchor-only - hold only anchors once nothing walks the dense entries,
		// dropping IsAnchor() and AnchorPlatformTime's double duty as the marker.
		FPositionQueue Positions;

		TSharedPtr<FSongMapChain> SongMapChain;

		float SampleRate {48000.0f};

		FReadCursor CreateReadCursor()
		{
			return FReadCursor(Positions);
		}

		// Locks and returns the newest entry. The ref holds the slot lock for its lifetime, so hold gingerly.
		FScopedItemPeekRef PeekLastWritten() const
		{
			return Positions.PeekLastWritten();
		}

		// Look up a previously-written position by ring location.
		// Null if Pos is invalid or the serial no longer matches (ring wrap or history reset).
		// Producer only: unlocked, which is safe because it is the only writer.
		const FMidiClockSongPosition* GetIfValid(FBufferPosition Pos) const
		{
			if (!Pos.IsValid())
			{
				return nullptr;
			}
			const auto Entry = Positions.GetEntryUnlocked(Pos.Index);
			return (Entry.Serial == Pos.Serial) ? Entry.Item : nullptr;
		}

		// Song time at real time PlatformTimeSeconds plus delta OffsetSeconds. Split so the dead stream cap applies
		// to the real time alone, and an offset still projects past it. Unset before the first anchor.
		HARMONIXMETASOUND_API TOptional<FAnchoredSongTime> GetSongTimeAtPlatformTime(const ISongMapEvaluator& SongMaps,
			double PlatformTimeSeconds, double OffsetSeconds = 0.0) const;

		TSharedPtr<const FSongMapChain> GetLatestMapsForConsumer()
		{
			SongMapChain = SongMapChain->GetLatest();
			return SongMapChain;
		}

		TSharedPtr<const FSongMapChain> GetLatestMapsForProducer() const
		{
			return SongMapChain->GetLatest();
		}

		void UpdateMaps(TSharedPtr<const ISongMapEvaluator> Maps, int32 InFirstTickInLoop, int32 InLoopLengthTicks)
		{
			SongMapChain->Update(Maps, InFirstTickInLoop, InLoopLengthTicks);
		}
	};
}

// Declare reference types OUT of the namespace...
DECLARE_METASOUND_DATA_REFERENCE_TYPES_NO_ALIASES(HarmonixMetasound::Analysis::FMidiClockSongPosition, HARMONIXMETASOUND_API)
