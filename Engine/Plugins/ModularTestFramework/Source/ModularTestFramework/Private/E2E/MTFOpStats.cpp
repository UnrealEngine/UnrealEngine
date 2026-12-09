// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "E2E/MTFOpStats.h"

#include "Algo/Sort.h"
#include "E2E/MTFE2ELog.h"
#include "E2E/MTFMetrics.h"
#include "E2E/MTFOpStatsTestHook.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"

TRACE_DECLARE_ATOMIC_INT_COUNTER(MTFOpsSent, TEXT("MTF/OpsSent"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(MTFOpsReceived, TEXT("MTF/OpsReceived"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(MTFOpBytesSent, TEXT("MTF/OpBytesSent"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(MTFOpBytesReceived, TEXT("MTF/OpBytesReceived"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(MTFOpResends, TEXT("MTF/OpResends"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(MTFStatePushes, TEXT("MTF/StatePushes"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(MTFStatePushBytes, TEXT("MTF/StatePushBytes"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(MTFStatePushGaps, TEXT("MTF/StatePushGaps"));

namespace UE::MTF::Private
{
	namespace
	{
		constexpr int32 MaxSamples = 16384;
		constexpr int32 MaxOpSamples = 2048;
		constexpr int32 MaxTopOps = 5;

		TAutoConsoleVariable<bool> CVarOpStats(
			TEXT("MTF.E2E.OpStats"),
			false,
			TEXT("Record per-op stats (round trips, resends, state pushes, deferrals) and log the op stats line per test. 0: none of that is recorded or logged; the trace counters, the metrics line and the worker trace op names stay."));

		float GetPercentile(const TArray<float>& SortedSamples, float Fraction)
		{
			if (SortedSamples.IsEmpty())
			{
				return 0.0f;
			}
			return SortedSamples[FMath::Clamp(FMath::CeilToInt32(SortedSamples.Num() * Fraction) - 1, 0, SortedSamples.Num() - 1)];
		}
	}

	void FMTFOpStats::Record(FName OpName, int32 ArgBytes, int32 ReplyBytes, double Seconds, double HopSeconds, bool bDeferredRoundTrip)
	{
		if (!IsEnabled())
		{
			return;
		}

		const float Milliseconds = static_cast<float>(Seconds * 1000.0);
		const float HopMilliseconds = static_cast<float>(HopSeconds * 1000.0);

		FScopeLock ScopeLock(&Lock);

		FOpEntry& Entry = Ops.FindOrAdd(OpName);
		if (Entry.Samples.Max() == 0)
		{
			Entry.Samples.Reserve(MaxOpSamples);
		}
		if (AllSamples.Max() == 0)
		{
			AllSamples.Reserve(MaxSamples);
		}

		++Entry.Count;
		Entry.ArgBytes += ArgBytes;
		Entry.ReplyBytes += ReplyBytes;
		Entry.SumMilliseconds += Milliseconds;
		Entry.MaxMilliseconds = FMath::Max(Entry.MaxMilliseconds, Milliseconds);
		if (Entry.Samples.Num() < MaxOpSamples)
		{
			Entry.Samples.Add(Milliseconds);
		}

		if (!bDeferredRoundTrip)
		{
			if (AllSamples.Num() < MaxSamples)
			{
				AllSamples.Add(Milliseconds);
			}
			else
			{
				++DroppedSamples;
			}
		}

		SumHopMilliseconds += HopMilliseconds;
		MaxHopMilliseconds = FMath::Max(MaxHopMilliseconds, HopMilliseconds);
	}

	FName FMTFOpStats::GetHashedOpName(uint64 OpHash)
	{
		FScopeLock ScopeLock(&Lock);

		if (const FName* Existing = HashedNames.Find(OpHash))
		{
			return *Existing;
		}
		return HashedNames.Add(OpHash, FName(*FString::Printf(TEXT("Hash_%llx"), OpHash)));
	}

	bool FMTFOpStats::ConsumeSummaryLine(const TCHAR* Label, bool bWorker, FString& OutLine)
	{
		FScopeLock ScopeLock(&Lock);

		if (!IsEnabled())
		{
			ResetLocked();
			return false;
		}

		using FOpPair = TPair<FName, FOpEntry>;
		TArray<FOpPair*> TopOps;
		int32 TotalCount = 0;
		int64 TotalArgBytes = 0;
		int64 TotalReplyBytes = 0;
		double TotalMilliseconds = 0.0;
		float MaxMilliseconds = 0.0f;
		for (FOpPair& Pair : Ops)
		{
			if (Pair.Value.Count == 0)
			{
				continue;
			}
			TotalCount += Pair.Value.Count;
			TotalArgBytes += Pair.Value.ArgBytes;
			TotalReplyBytes += Pair.Value.ReplyBytes;
			TotalMilliseconds += Pair.Value.SumMilliseconds;
			MaxMilliseconds = FMath::Max(MaxMilliseconds, Pair.Value.MaxMilliseconds);
			TopOps.Add(&Pair);
		}

		const int32 StatePushCount = StatePushes.load(std::memory_order_relaxed);
		const int32 StatePushGapCount = StatePushGaps.load(std::memory_order_relaxed);
		const bool bNothingRecorded = (TotalCount == 0) && (StatePushCount == 0) && (StatePushGapCount == 0) && (Resends.load(std::memory_order_relaxed) == 0) && (ScheduledOps == 0) && (DeferredReplies == 0);
		if (bNothingRecorded)
		{
			ResetLocked();
			return false;
		}

		AllSamples.Sort();
		const float P50 = GetPercentile(AllSamples, 0.5f);
		const float P95 = GetPercentile(AllSamples, 0.95f);
		const int32 ResendCount = Resends.load(std::memory_order_relaxed);
		const int32 SafeTotalCount = FMath::Max(TotalCount, 1);

		if (bWorker)
		{
			OutLine = FString::Printf(TEXT("MTF worker op stats (%ls): %d ops, %.1f KB in, %.1f KB out, game thread run avg %.2f ms p95 %.2f ms max %.2f ms, bus to game thread avg %.2f ms max %.2f ms, duplicate dispatches %d;"),
				Label, TotalCount, TotalArgBytes / 1024.0, TotalReplyBytes / 1024.0, TotalMilliseconds / SafeTotalCount, P95, MaxMilliseconds, SumHopMilliseconds / SafeTotalCount, MaxHopMilliseconds, ResendCount);
		}
		else
		{
			OutLine = FString::Printf(TEXT("MTF op stats %ls: %d ops, %.1f KB out, %.1f KB in, round trip p50 %.1f ms p95 %.1f ms max %.1f ms, resends %d;"),
				Label, TotalCount, TotalArgBytes / 1024.0, TotalReplyBytes / 1024.0, P50, P95, MaxMilliseconds, ResendCount);
		}

		if ((StatePushCount > 0) || (StatePushGapCount > 0))
		{
			OutLine += FString::Printf(TEXT(" state pushes %d (%.1f KB), push gaps %d;"), StatePushCount, StatePushBytes.load(std::memory_order_relaxed) / 1024.0, StatePushGapCount);
		}

		if (DeferredReplies > 0 || ScheduledOps > 0)
		{
			OutLine += FString::Printf(TEXT(" deferred=%d timeouts=%d frames(avg/max)=%.1f/%lld scheduled=%d late=%d;"), DeferredReplies, DeferTimeouts, static_cast<double>(SumDeferFrames) / FMath::Max(DeferredReplies, 1), MaxDeferFrames, ScheduledOps, LateScheduledOps);
		}

		if (DroppedSamples > 0)
		{
			OutLine += FString::Printf(TEXT(" [percentiles over the first %d ops]"), MaxSamples);
		}

		OutLine += TEXT(" top:");

		Algo::Sort(TopOps, [](const FOpPair* A, const FOpPair* B)
		{
			return A->Value.Count > B->Value.Count;
		});
		const int32 TopCount = FMath::Min(TopOps.Num(), MaxTopOps);
		for (int32 Index = 0; Index < TopCount; ++Index)
		{
			FOpEntry& Entry = TopOps[Index]->Value;
			Entry.Samples.Sort();
			OutLine += FString::Printf(TEXT("%ls %ls %d (%.1f ms p95)"), Index == 0 ? TEXT("") : TEXT(","), *TopOps[Index]->Key.ToString(), Entry.Count, GetPercentile(Entry.Samples, 0.95f));
		}

		ResetLocked();
		return true;
	}

	void FMTFOpStats::AddDeferredReply(int64 Frames, bool bTimedOut)
	{
		if (!IsEnabled())
		{
			return;
		}

		FScopeLock ScopeLock(&Lock);
		++DeferredReplies;
		DeferTimeouts += bTimedOut ? 1 : 0;
		SumDeferFrames += Frames;
		MaxDeferFrames = FMath::Max(MaxDeferFrames, Frames);
	}

	void FMTFOpStats::AddScheduled(bool bLate)
	{
		if (!IsEnabled())
		{
			return;
		}

		FScopeLock ScopeLock(&Lock);
		++ScheduledOps;
		LateScheduledOps += bLate ? 1 : 0;
	}

	void FMTFOpStats::Reset()
	{
		FScopeLock ScopeLock(&Lock);
		ResetLocked();
	}

	void FMTFOpStats::ResetLocked()
	{
		for (TPair<FName, FOpEntry>& Pair : Ops)
		{
			Pair.Value.Count = 0;
			Pair.Value.ArgBytes = 0;
			Pair.Value.ReplyBytes = 0;
			Pair.Value.SumMilliseconds = 0.0;
			Pair.Value.MaxMilliseconds = 0.0f;
			Pair.Value.Samples.Reset();
		}
		AllSamples.Reset();
		DroppedSamples = 0;
		SumHopMilliseconds = 0.0;
		MaxHopMilliseconds = 0.0f;
		DeferredReplies = 0;
		DeferTimeouts = 0;
		SumDeferFrames = 0;
		MaxDeferFrames = 0;
		ScheduledOps = 0;
		LateScheduledOps = 0;
		Resends.store(0, std::memory_order_relaxed);
		StatePushes.store(0, std::memory_order_relaxed);
		StatePushBytes.store(0, std::memory_order_relaxed);
		StatePushGaps.store(0, std::memory_order_relaxed);
	}

	FMTFOpStats& GetControllerOpStats()
	{
		static FMTFOpStats Stats;
		return Stats;
	}

	FMTFOpStats& GetWorkerOpStats()
	{
		static FMTFOpStats Stats;
		return Stats;
	}

	void LogAndResetControllerOpStats(const FString& TestLabel)
	{
		TArray<FMTFMetricEntry> Metrics;
		UE::MTF::GetControllerMetrics(Metrics);
		UE::MTF::ResetControllerMetrics();

		TArray<FString> Lines;
		ConsumeControllerSummaryLines(GetControllerOpStats(), TestLabel, Metrics, Lines);
		for (const FString& Line : Lines)
		{
			UE_LOGF(LogMTFE2EProc, Log, "%ls", *Line);
		}
	}

	void LogAndResetWorkerOpStats(const TCHAR* Label)
	{
		FString Line;
		if (GetWorkerOpStats().ConsumeSummaryLine(Label, /*bWorker=*/true, Line))
		{
			UE_LOGF(LogMTFE2EProc, Log, "%ls", *Line);
		}
	}
}

#if !UE_BUILD_SHIPPING
bool UE::MTF::BuildOpStatsSummaryForTest(const TCHAR* Label, bool bWorker, TConstArrayView<FMTFOpStatsTestSample> Samples, int32 StatePushCount, int64 StatePushBytes, int32 StatePushGaps, FString& OutLine, bool& bOutWindowReset, const FMTFOpStatsDeferTestInput& DeferInput)
{
	Private::FMTFOpStats Stats;
	for (const FMTFOpStatsTestSample& Sample : Samples)
	{
		Stats.Record(Sample.OpName, Sample.ArgBytes, Sample.ReplyBytes, Sample.Seconds, 0.0, Sample.bDeferredRoundTrip);
	}
	for (int32 Index = 0; Index < DeferInput.DeferredReplyCount; ++Index)
	{
		Stats.AddDeferredReply(DeferInput.FramesPerReply, Index < DeferInput.TimeoutCount);
	}
	for (int32 Index = 0; Index < DeferInput.ScheduledCount; ++Index)
	{
		Stats.AddScheduled(Index < DeferInput.LateScheduledCount);
	}
	Stats.AddStatePushes(StatePushCount, StatePushBytes);
	Stats.AddStatePushGaps(StatePushGaps);
	for (int32 Index = 0; Index < DeferInput.ResendCount; ++Index)
	{
		Stats.AddResend();
	}

	if (DeferInput.bEnableBeforeConsume)
	{
		Private::CVarOpStats->Set(true, ECVF_SetByCode);
	}

	const bool bHadSummary = Stats.ConsumeSummaryLine(Label, bWorker, OutLine);

	FString SecondLine;
	bOutWindowReset = !Stats.ConsumeSummaryLine(Label, bWorker, SecondLine);
	return bHadSummary;
}
#endif

void UE::MTF::Private::ConsumeControllerSummaryLines(FMTFOpStats& Stats, const FString& TestLabel, TConstArrayView<FMTFMetricEntry> Metrics, TArray<FString>& OutLines)
{
	FString OpStatsLine;
	if (Stats.ConsumeSummaryLine(*TestLabel, /*bWorker=*/false, OpStatsLine))
	{
		OutLines.Add(MoveTemp(OpStatsLine));
	}

	if (!Metrics.IsEmpty())
	{
		OutLines.Add(UE::MTF::FormatMetricsSummaryLine(*TestLabel, Metrics));
	}
}

bool UE::MTF::Private::FMTFOpStats::IsEnabled()
{
	return CVarOpStats.GetValueOnAnyThread();
}
