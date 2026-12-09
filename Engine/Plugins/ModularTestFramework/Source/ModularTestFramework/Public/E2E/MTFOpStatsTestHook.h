// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "E2E/MTFMetrics.h"
#include "UObject/NameTypes.h"

#if !UE_BUILD_SHIPPING

namespace UE::MTF
{
	struct FMTFOpStatsTestSample
	{
		FName OpName;
		int32 ArgBytes = 0;
		int32 ReplyBytes = 0;
		double Seconds = 0.0;
		bool bDeferredRoundTrip = false;
	};

	// Worker deferred reply, frame schedule and resend counters to record into the throw-away window.
	struct FMTFOpStatsDeferTestInput
	{
		int32 DeferredReplyCount = 0;
		int32 TimeoutCount = 0;
		int64 FramesPerReply = 0;
		int32 ScheduledCount = 0;
		int32 LateScheduledCount = 0;
		int32 ResendCount = 0;

		// Sets MTF.E2E.OpStats to true after everything above is recorded and before the summary is built, so a counter recorded while the cvar was off shows up as a non-empty window.
		bool bEnableBeforeConsume = false;
	};

	// Test seam: records the samples and state push totals into a throw-away stats window and builds its summary line the way the controller (bWorker false) or worker (bWorker true) logs it.
	// Returns false when the window is empty. bOutWindowReset is true when a second summary right after the first finds the window empty. Trace counters still see the state push totals.
	MODULARTESTFRAMEWORK_API bool BuildOpStatsSummaryForTest(const TCHAR* Label, bool bWorker, TConstArrayView<FMTFOpStatsTestSample> Samples, int32 StatePushCount, int64 StatePushBytes, int32 StatePushGaps, FString& OutLine, bool& bOutWindowReset, const FMTFOpStatsDeferTestInput& DeferInput = FMTFOpStatsDeferTestInput());

	// One metrics snapshot as a worker would push it. Snapshots with the same WorkerIndex are the same worker; one with a sequence at or below the worker's last is ignored.
	struct FMTFMetricsTestSnapshot
	{
		int32 WorkerIndex = 0;
		int64 Sequence = 0;
		double ReceiveSeconds = 0.0;
		TArray<FMTFMetricEntry> Entries;
	};

	// Test seam: how many metrics snapshots (frame pushes and op replies) the controller kept since the process started. Counts all workers.
	MODULARTESTFRAMEWORK_API int32 GetControllerMetricSnapshotCountForTest();

	// Test seam: records OpSamples into a throw-away op stats window, applies Snapshots to a throw-away controller metric store, adds LocalEntries as values recorded in this process, and builds the lines the controller logs after a test (op stats line first, metrics line second).
	// OutCombined gets the combined metric values the metrics line was built from.
	MODULARTESTFRAMEWORK_API void BuildControllerSummaryLinesForTest(const TCHAR* Label, TConstArrayView<FMTFOpStatsTestSample> OpSamples, TConstArrayView<FMTFMetricsTestSnapshot> Snapshots, TConstArrayView<FMTFMetricEntry> LocalEntries, TArray<FString>& OutLines, TArray<FMTFMetricEntry>& OutCombined);
}

#endif
