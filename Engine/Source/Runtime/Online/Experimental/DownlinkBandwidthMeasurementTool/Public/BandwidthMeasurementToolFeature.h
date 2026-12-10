// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// This header must only include Core headers.
//
// DownlinkBandwidthAllocator consumes this interface through PrivateIncludePathModuleNames, so it
// compiles this header without linking or depending on DownlinkBandwidthMeasurementTool, and finds
// the implementation at runtime through IModularFeatures.
//
// Keep the UCLASS and anything else that needs Engine in DownlinkBandwidthMeasurementToolSubsystem.h.

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Features/IModularFeature.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#include <atomic>

// --- Telemetry Data ---
struct FBandwidthSnapshotData
{
	std::atomic<uint64> FinishRequestCount = 0;
	std::atomic<uint64> CompleteRequestCount = 0;
	std::atomic<uint64> PostWarmupCompleteRequestCount = 0;
	uint64 RecentReportedBytesReceived = 0;
	double RecentMeasurementTime = 0.0;
	uint64 RecentMeasurementInBps = 0;
	uint64 RecentMeasurementCount = 0;
	uint64 RecentAverageInBps = 0;
};

// Copy of the telemetry, taken under the implementation's lock. Safe to keep and to read on any thread.
struct FBandwidthTelemetrySnapshot
{
	uint64 FinishRequestCount = 0;
	uint64 CompleteRequestCount = 0;
	uint64 PostWarmupCompleteRequestCount = 0;
	uint64 RecentReportedBytesReceived = 0;
	double RecentMeasurementTime = 0.0;
	uint64 RecentMeasurementInBps = 0;
	uint64 RecentMeasurementCount = 0;
	uint64 RecentAverageInBps = 0;
	TArray<uint64> RecentHistory;
};

class IBandwidthMeasurementToolFeature : public IModularFeature
{
public:
	static FName GetModuleFeatureName() { return "BandwidthMeasurementTool"; }

	// Measurement quality stats
	struct FMeasurementQualityStats
	{
		float VariancePercent = 0.f; // Coefficient of variation as percentage
		uint64 MinBps = 0;
		uint64 MaxBps = 0;
	};

	virtual bool IsConfigured() = 0;

	// Returns true if enabled via CVar
	virtual bool IsGloballyEnabled() = 0;

	// Needs to be called by implementing code during startup to prepare BWMT for use
	virtual void PerformInitialConfiguration() = 0;

	virtual void SetDownloadingAllowed(const bool bCanDownload) = 0;

	// Assign to call back function to report when measurement is complete
	virtual void RegisterForCompletedMeasurement(TFunction<void(uint64)>&& FunctionPtr) = 0;

	// Trigger measurement
	virtual void BeginMeasurement() = 0;

	// Report out measurement completion
	virtual bool IsBandwidthBeingMeasured() const = 0;

	// Get delay time needed for measurement
	virtual float GetTimeNeededForMeasurement() const = 0;

	// Returns a consistent copy of the telemetry data. Safe to call from any thread.
	virtual FBandwidthTelemetrySnapshot GetTelemetrySnapshot() const = 0;

	// Computes quality stats from recent measurement history. Returns empty if insufficient data.
	virtual TOptional<FMeasurementQualityStats> ComputeMeasurementQuality() const = 0;
};

namespace UE::BandwidthMeasurement
{
	// Delegate receives a measurement in Bytes Per Second
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnMeasurementComplete, uint64);
}
