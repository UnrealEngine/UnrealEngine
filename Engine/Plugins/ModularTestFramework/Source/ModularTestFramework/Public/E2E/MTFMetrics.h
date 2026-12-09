// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "UObject/NameTypes.h"

#include "MTFMetrics.generated.h"

// Metrics: a worker records named numeric values (counter, max, last value) from anywhere on any thread; the controller reads the combined values of all workers and logs one summary line per test next to the op stats line.
// Values ride the state channel push path (MTFStateChannels.h) as a built-in channel that a worker sets up on its first op reply after a metric exists, so a process that records no metric sends nothing.
enum class EMTFMetricKind : uint8
{
	// Values add up.
	Counter,
	// The largest value recorded.
	Max,
	// The most recent value recorded.
	Last,
};

USTRUCT()
struct FMTFMetricEntry
{
	GENERATED_BODY()

	UPROPERTY()
	FName Name;

	// EMTFMetricKind.
	UPROPERTY()
	uint8 Kind = 0;

	UPROPERTY()
	double Value = 0.0;

	// FPlatformTime::Seconds in the recording process when the value last changed. Orders last-value metrics of several workers, which share one machine clock.
	UPROPERTY()
	double UpdateSeconds = 0.0;
};

// State pushed by the built-in metrics channel.
USTRUCT()
struct FMTFMetricsState
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FMTFMetricEntry> Entries;
};

// Named metric values and their aggregation. Not thread safe.
class FMTFMetricSet
{
public:
	// Folds Value into the metric Name by Kind, stamped with the current time; the first value of a metric is stored as is. Returns false when Name already exists with another kind.
	MODULARTESTFRAMEWORK_API bool Add(FName Name, EMTFMetricKind Kind, double Value);

	// Adds each entry the way Add does, so counters sum and max keeps the largest; last takes the incoming value unless the stored one has a newer UpdateSeconds.
	MODULARTESTFRAMEWORK_API void Merge(TConstArrayView<FMTFMetricEntry> NewEntries);

	// Entries sorted by name.
	MODULARTESTFRAMEWORK_API void ToEntries(TArray<FMTFMetricEntry>& OutEntries) const;

	MODULARTESTFRAMEWORK_API bool Find(FName Name, double& OutValue) const;

	bool IsEmpty() const
	{
		return Entries.IsEmpty();
	}

	void Reset()
	{
		Entries.Reset();
	}

private:
	bool Fold(FName Name, EMTFMetricKind Kind, double Value, double UpdateSeconds);

	TMap<FName, FMTFMetricEntry> Entries;
};

namespace UE::MTF
{
	// Kill switch MTF.E2E.Metrics (default on). Off: the record functions below do nothing and the read functions find nothing.
	MODULARTESTFRAMEWORK_API bool IsMetricsEnabled();

	// Worker side, any thread. Return false when the switch is off, Name is None or Name already exists with another kind.
	// Published with the next op reply, or by a frame push (at most 10 a second) after a record; a value recorded after the last op of a test is not summarized.
	MODULARTESTFRAMEWORK_API bool AddMetricCounter(FName Name, double Delta = 1.0);
	MODULARTESTFRAMEWORK_API bool RecordMetricMax(FName Name, double Value);
	MODULARTESTFRAMEWORK_API bool SetMetricLast(FName Name, double Value);

	// Controller side, game thread. Combines the latest values of every worker (counters sum, max keeps the largest, last takes the value that changed most recently) with values recorded in this process.
	// A worker's values include everything its replies carried, so values recorded by an op are visible after that op returns.
	MODULARTESTFRAMEWORK_API void GetControllerMetrics(TArray<FMTFMetricEntry>& OutEntries);
	MODULARTESTFRAMEWORK_API bool GetControllerMetric(FName Name, double& OutValue);

	// The summary line the controller logs after a test. Returns false when no metric has a value. Does not reset anything.
	MODULARTESTFRAMEWORK_API bool GetControllerMetricsSummaryLine(const FString& Label, FString& OutLine);

	// Drops the controller's cached worker values and this process's recorded values. Called when a test ends. Workers keep theirs: the MultiProcess backend tells each live worker to reset at the same point (ResetPerTestState).
	MODULARTESTFRAMEWORK_API void ResetControllerMetrics();

	// "MTF metrics <Label>: <name>=<value> (<kind>), ...;" with entries in the order given.
	MODULARTESTFRAMEWORK_API FString FormatMetricsSummaryLine(const TCHAR* Label, TConstArrayView<FMTFMetricEntry> Entries);
}
