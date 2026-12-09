// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "UObject/NameTypes.h"

#include <atomic>

struct FMTFMetricEntry;

// Trace counters, one set per process: ops and bytes this process sent and received on the op wire.
// Controller: dispatches out, replies in. Worker: replies out, dispatches in.
TRACE_DECLARE_ATOMIC_INT_COUNTER_EXTERN(MTFOpsSent);
TRACE_DECLARE_ATOMIC_INT_COUNTER_EXTERN(MTFOpsReceived);
TRACE_DECLARE_ATOMIC_INT_COUNTER_EXTERN(MTFOpBytesSent);
TRACE_DECLARE_ATOMIC_INT_COUNTER_EXTERN(MTFOpBytesReceived);
// Controller: dispatches re-sent unacked. Worker: dispatches it had already seen.
TRACE_DECLARE_ATOMIC_INT_COUNTER_EXTERN(MTFOpResends);
// State channel snapshots and their payload bytes. Controller: received. Worker: sent (frame pushes and reply attachments).
TRACE_DECLARE_ATOMIC_INT_COUNTER_EXTERN(MTFStatePushes);
TRACE_DECLARE_ATOMIC_INT_COUNTER_EXTERN(MTFStatePushBytes);
// Controller: snapshots skipped after a gap that history could not repair.
TRACE_DECLARE_ATOMIC_INT_COUNTER_EXTERN(MTFStatePushGaps);

namespace UE::MTF::Private
{
	// Per-op-name counts, payload sizes and timings for one window (a controller test or a worker log interval).
	// Thread safe: bus threads and the game thread record into it. Samples are capped, so percentiles cover the first samples of a long window.
	class FMTFOpStats
	{
	public:
		// The MTF.E2E.OpStats cvar. Off: the counters below and Record keep nothing and callers skip their per-op naming work.
		static bool IsEnabled();

		// ArgBytes/ReplyBytes: marshalled argument and return payload sizes. Seconds: controller round trip or worker game thread run time. HopSeconds: worker bus receipt to game thread start (0 on the controller).
		// bDeferredRoundTrip: the round trip waited on a deferred reply; it counts under its op name but stays out of the percentiles so latency stays comparable.
		void Record(FName OpName, int32 ArgBytes, int32 ReplyBytes, double Seconds, double HopSeconds = 0.0, bool bDeferredRoundTrip = false);

		// Worker: a deferred reply went out Frames after its op ran; bTimedOut when its timeout ended it.
		void AddDeferredReply(int64 Frames, bool bTimedOut);

		// Worker: an op was parked for a frame schedule; bLate when its target frame had already passed.
		void AddScheduled(bool bLate);

		// Trace counters stay on when the cvar is off.
		void AddResend()
		{
			if (IsEnabled())
			{
				Resends.fetch_add(1, std::memory_order_relaxed);
			}
		}

		void AddStatePushes(int32 Count, int64 Bytes)
		{
			if (IsEnabled())
			{
				StatePushes.fetch_add(Count, std::memory_order_relaxed);
				StatePushBytes.fetch_add(Bytes, std::memory_order_relaxed);
			}
			TRACE_COUNTER_ADD(MTFStatePushes, Count);
			TRACE_COUNTER_ADD(MTFStatePushBytes, Bytes);
		}

		void AddStatePushGaps(int32 Count)
		{
			if (IsEnabled())
			{
				StatePushGaps.fetch_add(Count, std::memory_order_relaxed);
			}
			TRACE_COUNTER_ADD(MTFStatePushGaps, Count);
		}

		// Stable name for ops that travel by hash and carry no function name.
		FName GetHashedOpName(uint64 OpHash);

		// Builds the one-line summary and resets the window. Returns false (and resets) when no op was recorded.
		bool ConsumeSummaryLine(const TCHAR* Label, bool bWorker, FString& OutLine);

		// Drops the window without a summary.
		void Reset();

	private:
		struct FOpEntry
		{
			int32 Count = 0;
			int64 ArgBytes = 0;
			int64 ReplyBytes = 0;
			double SumMilliseconds = 0.0;
			float MaxMilliseconds = 0.0f;
			TArray<float> Samples;
		};

		void ResetLocked();

		FCriticalSection Lock;
		TMap<FName, FOpEntry> Ops;
		TMap<uint64, FName> HashedNames;
		TArray<float> AllSamples;
		int32 DroppedSamples = 0;
		double SumHopMilliseconds = 0.0;
		float MaxHopMilliseconds = 0.0f;
		int32 DeferredReplies = 0;
		int32 DeferTimeouts = 0;
		int64 SumDeferFrames = 0;
		int64 MaxDeferFrames = 0;
		int32 ScheduledOps = 0;
		int32 LateScheduledOps = 0;
		std::atomic<int32> Resends{0};
		std::atomic<int32> StatePushes{0};
		std::atomic<int64> StatePushBytes{0};
		std::atomic<int32> StatePushGaps{0};
	};

	FMTFOpStats& GetControllerOpStats();
	FMTFOpStats& GetWorkerOpStats();

	// Logs the controller summary for the finished test (the op stats line, then the metrics line when metrics have values), starts a new op stats window and drops the metric values.
	void LogAndResetControllerOpStats(const FString& TestLabel);

	// Consumes Stats and appends the op stats line (when the window had ops or pushes) and then the metrics line (when Metrics is not empty) for TestLabel.
	void ConsumeControllerSummaryLines(FMTFOpStats& Stats, const FString& TestLabel, TConstArrayView<FMTFMetricEntry> Metrics, TArray<FString>& OutLines);

	// Logs the worker summary when ops ran since the last call and starts a new window.
	void LogAndResetWorkerOpStats(const TCHAR* Label);
}
