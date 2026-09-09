// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// This header must only include Core headers.
//
// DownlinkBandwidthManager consumes this interface through PrivateIncludePathModuleNames, so it
// compiles this header without linking or depending on DownlinkBandwidthMeasurementTool. That
// module depends on Engine, and Engine depends on DownlinkBandwidthManager transitively via
// IoStoreOnDemand, so a real dependency would form a circular module reference.
//
// Adding an Engine or CoreUObject include here will break DownlinkBandwidthManager. Keep the
// UCLASS and anything else that needs Engine in DownlinkBandwidthMeasurementToolSubsystem.h.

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
	std::atomic<uint64> RecentReportedBytesReceived = 0;
	std::atomic<double> RecentMeasurementTime = 0;
	std::atomic<uint64> RecentMeasurementInBps = 0;
	std::atomic<uint64> RecentMeasurementCount = 0;
	std::atomic<uint64> RecentAverageInBps = 0;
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

	// Get the bandwidth measurement data for telemetry reporting
	virtual const FBandwidthSnapshotData& GetTelemetryData() const = 0;

	// Computes quality stats from recent measurement history. Returns empty if insufficient data.
	virtual TOptional<FMeasurementQualityStats> ComputeMeasurementQuality() const = 0;
};

namespace UE::BandwidthMeasurement
{
	// Delegate receives a measurement in Bytes Per Second
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnMeasurementComplete, uint64);
}
