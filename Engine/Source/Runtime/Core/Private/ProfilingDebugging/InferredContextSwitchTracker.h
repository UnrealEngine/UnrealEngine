// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"

namespace UE::PlatformEvents
{

/**
 * Infers one thread's on-CPU intervals from its cumulative CPU time, read at each of its CPU-profiler scope events.
 * Off-CPU time between two events is placed at the end of that segment, so a gap's position is known only to the segment.
 */
struct FInferredContextSwitchTracker
{
	enum class EResult : uint8
	{
		None,
		/** First event: an interval opened here. */
		Started,
		/** The thread was off the CPU since the previous event: the open interval closed and a new one opened here. */
		Gap,
		/** The open interval reached MaxRunTicks and was emitted so live traces stay current; a new one opened here. */
		Split,
	};

	uint64 GapThresholdTicks = 0;
	uint64 MaxRunTicks = 0;
	uint64 PrevWall = 0;
	uint64 PrevCpu = 0;
	uint64 RunStart = 0;
	bool bStarted = false;

	/** Emit(Start, End) receives each closed interval; End never exceeds Wall and zero-length intervals are skipped. */
	template<class EmitFn>
	EResult OnEvent(uint64 Wall, uint64 Cpu, EmitFn&& Emit)
	{
		if (!bStarted)
		{
			bStarted = true;
			PrevWall = Wall;
			PrevCpu = Cpu;
			RunStart = Wall;
			return EResult::Started;
		}

		const uint64 WallDelta = Wall - PrevWall;
		// The two clocks are read a few instructions apart, so CPU time can exceed wall time by that much.
		const uint64 CpuDelta = (Cpu - PrevCpu) < WallDelta ? (Cpu - PrevCpu) : WallDelta;
		EResult Result = EResult::None;
		if (WallDelta - CpuDelta >= GapThresholdTicks)
		{
			const uint64 End = PrevWall + CpuDelta;
			if (End > RunStart)
			{
				Emit(RunStart, End);
			}
			RunStart = Wall;
			Result = EResult::Gap;
		}
		else if (Wall - RunStart >= MaxRunTicks)
		{
			Emit(RunStart, Wall);
			RunStart = Wall;
			Result = EResult::Split;
		}
		PrevWall = Wall;
		PrevCpu = Cpu;
		return Result;
	}

	/** Emits the open interval up to the last event, as when the thread exits; the next event starts a new one. */
	template<class EmitFn>
	void Close(EmitFn&& Emit)
	{
		if (bStarted && PrevWall > RunStart)
		{
			Emit(RunStart, PrevWall);
		}
		bStarted = false;
	}
};

/**
 * Keeps each core's intervals non-overlapping. An interval is cut against what the core recently emitted and only the
 * free pieces are emitted: a thread's last interval before a long block is published when it wakes, after the core
 * already received other threads' intervals for that time, and those earlier placements are the more certain ones.
 * The part of an interval up to the latest end the core has forgotten is dropped: it cannot be checked for overlap.
 */
struct FCoreIntervalClipper
{
	static constexpr uint32 kMaxCores = 8;
	static constexpr uint32 kHistory = 256;
	static constexpr uint32 kMaxPieces = 8;

	struct FRange
	{
		uint64 Start;
		uint64 End;
	};

	struct FCore
	{
		FRange History[kHistory];
		uint32 Count = 0;
		uint32 Next = 0;
		/** Latest end among the entries overwritten so far. */
		uint64 ForgottenEnd = 0;
	};

	FCore Cores[kMaxCores];
	/** A trimmed piece shorter than this is slack between two emitted intervals, not a run; it is dropped. Untrimmed intervals are always kept. */
	uint64 MinPieceTicks = 0;

	/** Emit(Start, End) receives each free piece of [Start, End) in time order; returns how many were emitted. */
	template<class EmitFn>
	uint32 Clip(uint8 Core, uint64 Start, uint64 End, EmitFn&& Emit)
	{
		if (Core >= kMaxCores)
		{
			return 0;
		}
		FCore& State = Cores[Core];
		const uint64 FreeStart = FMath::Max(Start, State.ForgottenEnd);
		if (FreeStart >= End)
		{
			return 0;
		}
		FRange Pieces[kMaxPieces] = { { FreeStart, End } };
		uint32 NumPieces = 1;
		for (uint32 Index = 0; Index < State.Count && NumPieces > 0; ++Index)
		{
			const FRange& Used = State.History[Index];
			for (uint32 Piece = 0; Piece < NumPieces;)
			{
				FRange& Current = Pieces[Piece];
				if (Used.End <= Current.Start || Used.Start >= Current.End)
				{
					++Piece;
					continue;
				}
				const bool bFreeBefore = Used.Start > Current.Start;
				const bool bFreeAfter = Used.End < Current.End;
				if (bFreeBefore && bFreeAfter)
				{
					// The piece after Used is left out when there is no room to track it.
					if (NumPieces < kMaxPieces)
					{
						Pieces[NumPieces++] = { Used.End, Current.End };
					}
					Current.End = Used.Start;
					++Piece;
				}
				else if (bFreeBefore)
				{
					Current.End = Used.Start;
					++Piece;
				}
				else if (bFreeAfter)
				{
					Current.Start = Used.End;
					++Piece;
				}
				else
				{
					// Fully covered; the piece swapped in has not been checked against Used yet.
					Pieces[Piece] = Pieces[--NumPieces];
				}
			}
		}

		// Splits and swaps above leave the pieces unordered; Insights stores events in arrival order and looks them up by start time.
		for (uint32 Piece = 1; Piece < NumPieces; ++Piece)
		{
			const FRange Range = Pieces[Piece];
			uint32 Slot = Piece;
			for (; Slot > 0 && Pieces[Slot - 1].Start > Range.Start; --Slot)
			{
				Pieces[Slot] = Pieces[Slot - 1];
			}
			Pieces[Slot] = Range;
		}

		uint32 Emitted = 0;
		for (uint32 Piece = 0; Piece < NumPieces; ++Piece)
		{
			const bool bTrimmed = Pieces[Piece].Start != Start || Pieces[Piece].End != End;
			if (bTrimmed && Pieces[Piece].End - Pieces[Piece].Start < MinPieceTicks)
			{
				continue;
			}
			Emit(Pieces[Piece].Start, Pieces[Piece].End);
			if (State.Count == kHistory)
			{
				// Entries leave in insertion order, not time order: a late entry placed in a gap can outlive younger ones.
				State.ForgottenEnd = FMath::Max(State.ForgottenEnd, State.History[State.Next].End);
			}
			State.History[State.Next] = Pieces[Piece];
			State.Next = (State.Next + 1) & (kHistory - 1);
			if (State.Count < kHistory)
			{
				++State.Count;
			}
			++Emitted;
		}
		return Emitted;
	}

	void Reset()
	{
		for (FCore& State : Cores)
		{
			State.Count = 0;
			State.Next = 0;
			State.ForgottenEnd = 0;
		}
	}
};

/** Another thread's next pending interval; its core was read when it started. */
struct FCoreIntervalHead
{
	uint8 Core;
	uint64 Start;
	uint64 End;
	/** That thread can preempt the one being placed: higher priority, or equal at the time-sliced lowest priority. */
	bool bPreempts;
};

/**
 * A thread reads its core only when an interval starts, so after a migration too short to register as a gap the
 * rest of the interval carries a stale core. A later interval starting on that core has a fresh read, which wins:
 * returns the index of the earliest head on Core starting inside (Start, End), or INDEX_NONE.
 */
inline int32 FindFreshCoreCut(uint8 Core, uint64 Start, uint64 End, const FCoreIntervalHead* Heads, int32 NumHeads)
{
	int32 CutIndex = INDEX_NONE;
	for (int32 Index = 0; Index < NumHeads; ++Index)
	{
		if (Heads[Index].Core == Core && Heads[Index].Start > Start && Heads[Index].Start < End)
		{
			End = Heads[Index].Start;
			CutIndex = Index;
		}
	}
	return CutIndex;
}

/** Where the part of an interval that a fresh read contradicted really ran. */
struct FStaleRemainderPlacement
{
	enum class EKind : uint8
	{
		/** Nothing is known: the time is left out and the thread shows as not running. */
		Dropped,
		/** The thread was preempted and resumed on the same core once the fresh interval ended. */
		AfterPreempter,
		/** The thread had migrated to the core its next interval starts on. */
		OnNextCore,
	};

	EKind Kind = EKind::Dropped;
	uint64 Start = 0;
	uint64 End = 0;
	uint8 Core = 0;
};

/**
 * Places [CutStart, End), the tail of an interval on Core that a fresh interval ending at FreshEnd contradicted,
 * from the thread's own next interval (bHasNext, NextStart, NextCore), which carries its next fresh core read.
 * Only a thread that can preempt it by priority (bFreshPreempts) can have preempted it; otherwise it left the core
 * on its own.
 */
inline FStaleRemainderPlacement PlaceStaleRemainder(uint8 Core, uint64 CutStart, uint64 End, uint64 FreshEnd, bool bFreshPreempts, bool bHasNext, uint64 NextStart, uint8 NextCore)
{
	using EKind = FStaleRemainderPlacement::EKind;
	if (!bHasNext)
	{
		return {};
	}
	if (NextCore != Core)
	{
		return { EKind::OnNextCore, CutStart, End, NextCore };
	}
	// Back on the same core: it ran after the preempter, unless it was not preempted at all or already had an event
	// while the preempter held the core; then it ran somewhere unknown.
	if (!bFreshPreempts || FreshEnd >= NextStart)
	{
		return {};
	}
	const uint64 Length = End - CutStart;
	return { EKind::AfterPreempter, FreshEnd, FMath::Min(FreshEnd + Length, NextStart), Core };
}

} // namespace UE::PlatformEvents
