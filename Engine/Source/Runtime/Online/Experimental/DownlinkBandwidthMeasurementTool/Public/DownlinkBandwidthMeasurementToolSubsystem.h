// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "BandwidthMeasurementToolFeature.h"
#include "Containers/Ticker.h"
#include "Templates/UnrealTemplate.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "HAL/IConsoleManager.h"
#include "Templates/UniquePtr.h"

#include "DownlinkBandwidthMeasurementToolSubsystem.generated.h"

#define UE_API DOWNLINKBANDWIDTHMEASUREMENTTOOL_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthMeasurementTool, Log, All);

class IHttpRequest;

/**
 * UDownlinkBandwidthMeasurementToolSubsystem
 *
 * Performs a CDN file download and uses it to measure bandwidth throughput.
 * Implements IBandwidthMeasurementToolFeature so other systems can access it with minimal dependencies
 */
UCLASS(MinimalAPI)
class UDownlinkBandwidthMeasurementToolSubsystem : public UGameInstanceSubsystem, public IBandwidthMeasurementToolFeature
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~ End USubsystem interface

	// --- API Functions ---

	// Returns true if the Tool is ready to perform Measurements
	UE_API bool IsConfigured() override;

	// Returns true if enabled via CVar
	UE_API bool IsGloballyEnabled() override;

	// Needs to be called by implementing code during startup to prepare BWMT for use
	UE_API void PerformInitialConfiguration() override;

	UE_API void SetDownloadingAllowed(const bool bCanDownload) override;

	// Assign to call back function to report when measurement is complete
	UE_API void RegisterForCompletedMeasurement(TFunction<void(uint64)>&& FunctionPtr) override;

	// Trigger measurement
	UE_API void BeginMeasurement() override;

	// Report out measurement completion
	UE_API bool IsBandwidthBeingMeasured() const override;

	// Get delay time needed for measurement
	UE_API float GetTimeNeededForMeasurement() const override;

	// Returns Telemetry Data for reporting
	UE_API const FBandwidthSnapshotData& GetTelemetryData() const override;

	// --- Utility Functions ---
	void ClearHistory();

	void Log(bool bPrint);

private:
	// --- Internal Functions ---
	
	// Request Traffic from CDN
	void CreateRequestTraffic();

	// Tick-able Stop to call after time for measurement has passed
	void StopMeasuring();

	// Queue up bandwidth history
	void RecordBandwidthHistory(const uint64 CalculatedBytesPerSecond);

	// Calculate base average throughput
	void CalculateAverageBandwidth();

	// Apply any alterations to average throughput on case basis, maybe? Think platform needs
	void AugmentBandwidthMeasurement(uint64& MeasurementToAlterInBytes) const;

	// Helper function to manage uint64 rollover
	uint64 SafeIncrementForUInt64(const uint64 Base, const uint64 Increase) const;

	// --- Internal Members ---

	// If the BWMT has all configuration setup completed and is ready to perform a Measurement
	std::atomic<bool> bIsConfigured = false;

	// If the network type and settings allow downloads, we can perform a Measurement
	std::atomic<bool> bIsDownloadingAllowed = false;

	// Queue of fixed size for history average
	TArray<uint64> RequestMemoryThroughputHistory;

	// External reporting callback
	UE::BandwidthMeasurement::FOnMeasurementComplete OnBandwidthMeasurementComplete;

	// Current average throughput
	std::atomic<uint64> CurrentBandwidthMeasurementInBps = 0;

	// The total number of bytes received via http requests this measurement
	std::atomic<uint64> TotalBytesReceived = 0;

	// Fixed array of TSharedRef<IHttpRequest> to track request states
	TArray<TSharedRef<IHttpRequest, ESPMode::ThreadSafe>> ActiveRequests;

	// Tick handle needed to track current measurements time passage
	FTSTicker::FDelegateHandle MeasurementTimer;

	// Used to tell if the final request finished before hitting the maximum run time
	std::atomic<bool> bHasTheLastRequestFinishedEarly = false;

	// Denotes whether the Measurement Timer is running
	std::atomic<bool> bIsMeasuring = false;

	// Tick handle to track time for the "warm up" period
	FTSTicker::FDelegateHandle WarmupTimer;

	// State Tracking used to allow for communication line warmup
	std::atomic<bool> bReadyToMeasureAfterWarmupPeriod = false;

	// Wall-clock timestamp (FPlatformTime::Seconds) when post-warmup measurement began
	std::atomic<double> MeasurementStartTimestamp = 0.0;

	// Mutex to keep data consistent across multiple potential thread executions
	mutable FTransactionallySafeCriticalSection HistoryMutex;

public:
	// Computes quality stats from recent measurement history. Returns empty if insufficient data.
	UE_API TOptional<FMeasurementQualityStats> ComputeMeasurementQuality() const override;

private:
	// Storage structure for telemetry reporting
	FBandwidthSnapshotData TelemetryData;

	// Tracker for Enable state changes
	FDelegateHandle EnableChangedDelegate;

	//Console Commands are registered on Subsystem Initialize now so that the callbacks can reference Subsystem functionality
	TUniquePtr<FAutoConsoleCommand> ManualBandwidthMeasurementTestCommand;
	TUniquePtr<FAutoConsoleCommand> ClearMeasurementHistoryCommand;
	TUniquePtr<FAutoConsoleCommand> PrintTelemetryDataCommand;
};

#undef UE_API
