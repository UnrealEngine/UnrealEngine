// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "BaseBandwidthMeasurementMethod.h"
#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "Templates/SharedPointer.h"

#include <atomic>

class IHttpRequest;
struct FBandwidthSnapshotData;

/**
 * FHttpMeasurementMethod
 *
 * Measures downlink throughput by downloading from a CDN URL with several parallel HTTP requests
 * for a fixed window. Moved from UDownlinkBandwidthMeasurementToolSubsystem, with these changes:
 *  - The request timeout is the window plus warm-up plus a margin; the ticker ends the window.
 *  - Cancelled runs, and runs that end before warm-up finishes, report bValid = false.
 *  - Each run has a RunId; HTTP callbacks from earlier runs are ignored.
 * Must be created with MakeShared; HTTP callbacks hold weak references to it.
 */
class FHttpMeasurementMethod final : public IBandwidthMeasurementMethod, public TSharedFromThis<FHttpMeasurementMethod, ESPMode::ThreadSafe>
{
public:
	// The request counters in TelemetryData are updated live, as before the refactor
	explicit FHttpMeasurementMethod(FBandwidthSnapshotData& InTelemetryData) 
		: TelemetryData(InTelemetryData)
	{ 
	}

	virtual ~FHttpMeasurementMethod() override;

	//~ Begin IBandwidthMeasurementMethod interface
	virtual FName GetName() const override;
	virtual bool IsAvailable() const override;
	virtual bool Start(FOnMeasurementComplete&& InOnComplete) override;
	virtual void Cancel() override;
	virtual bool IsRunning() const override;
	virtual float GetTimeNeeded() const override;
	//~ End IBandwidthMeasurementMethod interface

	// Reads [BandwidthMeasurementTool] MeasurementUrl from GEngineIni into net.BWMT.MeasurementURL
	static void LoadConfiguration();

	// Gets the configured total measurement time
	// Licensees should look to modify net.BWMT.WarmupPeriod and net.BWMT.MeasurementTime to adjust this value
	static float GetConfiguredMeasurementTime();

private:
	// Request Traffic from CDN
	void CreateRequestTraffic(uint32 ThisRunId);

	// Ticker callbacks
	bool TickMeasurement(float InDeltaSeconds);
	bool TickWarmup(float InDeltaSeconds);

	// Stops timers and requests, then reports the result (was StopMeasuring)
	void Finish(const TCHAR* TerminationReason);

	// Raw throughput for this window (the first half of the old CalculateAverageBandwidth)
	FBandwidthMeasurementResult BuildResult(const TCHAR* TerminationReason) const;

	// Removes timers, unbinds and cancels requests; shared by Finish and the destructor
	void StopTimersAndRequests();

	// Reset Values for next cycle
	void ResetState();

	// Telemetry owned by the subsystem; outlives this object
	FBandwidthSnapshotData& TelemetryData;

	// Called once per Start, from Finish
	FOnMeasurementComplete OnComplete;

	// Fixed array of TSharedRef<IHttpRequest> to track request states
	TArray<TSharedRef<IHttpRequest, ESPMode::ThreadSafe>> ActiveRequests;

	// The total number of bytes received via http requests this measurement
	std::atomic<uint64> TotalBytesReceived = 0;

	// Tick handle needed to track current measurements time passage
	FTSTicker::FDelegateHandle MeasurementTimer;

	// Tick handle to track time for the "warm up" period
	FTSTicker::FDelegateHandle WarmupTimer;

	// State Tracking used to allow for communication line warmup
	std::atomic<bool> bReadyToMeasureAfterWarmupPeriod = false;

	// Wall-clock timestamp (FPlatformTime::Seconds) when post-warmup measurement began
	std::atomic<double> MeasurementStartTimestamp = 0.0;

	// Used to tell if the final request finished before hitting the maximum run time
	std::atomic<bool> bHasTheLastRequestFinishedEarly = false;

	// Denotes whether the Measurement Timer is running (moved from the subsystem)
	std::atomic<bool> bIsMeasuring = false;

	// Incremented by each Start; HTTP callbacks from an earlier run are ignored
	std::atomic<uint32> RunId = 0;
};