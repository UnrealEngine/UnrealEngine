// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "BandwidthMeasurementToolFeature.h"
#include "Containers/Map.h"
#include "HAL/IConsoleManager.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

#include "DownlinkBandwidthMeasurementToolSubsystem.generated.h"

#define UE_API DOWNLINKBANDWIDTHMEASUREMENTTOOL_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthMeasurementTool, Log, All);

class IBandwidthMeasurementMethod;
class FHttpMeasurementMethod;
struct FBandwidthMeasurementResult;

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
	
	// Queue up bandwidth history and return the average
	uint64 RecordAndAverageHistory(const FName MethodName, const uint64 CalculatedBytesPerSecond);

	// Apply any alterations to average throughput on case basis, maybe? Think platform needs
	void AugmentBandwidthMeasurement(uint64& MeasurementToAlterInBytes) const;

	// Manages measuring tools response after bandwidth measurement method has completed
	void HandleMethodDone(const FBandwidthMeasurementResult& Result);

	// --- Internal Members ---

	// If the BWMT has all configuration setup completed and is ready to perform a Measurement
	std::atomic<bool> bIsConfigured = false;

	// If the network type and settings allow downloads, we can perform a Measurement
	std::atomic<bool> bIsDownloadingAllowed = false;

	struct FMeasurementSamples
	{
		TArray<uint64> Samples;
	};

	// Collection of bandwidth measurement samples per method
	TMap<FName, FMeasurementSamples> HistoryByMethod;

	// External reporting callback
	UE::BandwidthMeasurement::FOnMeasurementComplete OnBandwidthMeasurementComplete;

	// Current average throughput
	std::atomic<uint64> CurrentBandwidthMeasurementInBps = 0;

	// Reference Pointer for HTTP method of measurement
	TSharedPtr<FHttpMeasurementMethod, ESPMode::ThreadSafe> HttpMethod;

	// Current measurement method for bandwidth
	IBandwidthMeasurementMethod* ActiveMethod = nullptr;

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
