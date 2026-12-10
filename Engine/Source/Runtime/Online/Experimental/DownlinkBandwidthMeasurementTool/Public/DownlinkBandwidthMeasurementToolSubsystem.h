// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "BandwidthMeasurementToolFeature.h"
#include "Containers/Map.h"
#include "HAL/IConsoleManager.h"
#include "Subsystems/EngineSubsystem.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

#include "DownlinkBandwidthMeasurementToolSubsystem.generated.h"

#define UE_API DOWNLINKBANDWIDTHMEASUREMENTTOOL_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthMeasurementTool, Log, All);

struct FBandwidthMeasurementResult;
class FHttpMeasurementMethod;
class IBandwidthMeasurementMethod;
class UGameInstance;

namespace BWMT
{
	enum class EBWMTProcessRole : uint8
	{
		Client,
		DedicatedServer
	};

	// Values returned by IBandwidthMeasurementMethod::GetName(). Public so game overrides of
	// IsMethodAllowed can compare against them without including Private headers.
	namespace MethodNames
	{
		inline const FName Http(TEXT("Http"));
	}
}


/**
 * UDownlinkBandwidthMeasurementToolSubsystem
 *
 * Process-wide engine subsystem that measures downlink bandwidth. Owns the measurement methods
 * (HTTP/CDN today), per-method history, telemetry and console commands. Game subclasses supply
 * policy through ShouldAutoConfigureOnInitialization() and IsMethodAllowed().
 * Implements IBandwidthMeasurementToolFeature so other systems can access it with minimal dependencies
 */
UCLASS(MinimalAPI)
class UDownlinkBandwidthMeasurementToolSubsystem : public UEngineSubsystem, public IBandwidthMeasurementToolFeature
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
	UE_API FBandwidthTelemetrySnapshot GetTelemetrySnapshot() const override;

	// Returns the given Client/DS role of the subsystem
	BWMT::EBWMTProcessRole GetRole() const { return Role; }

	// --- Utility Functions ---
	void ClearHistory();

	void Log(bool bPrint);

protected:
	// --- Configuration Functions ---

	// Primarily in place to allow licensees to determine if they wish to auto configure at initialization
	virtual bool ShouldAutoConfigureOnInitialization() const { return true; }

	// A Check to see if a provided measurement method can be run on the provided world
	UE_API virtual bool IsMethodAllowed(FName MethodName, const UWorld* World) const;

private:
	// --- Internal Functions ---
	
	// Records the result in history and telemetry under HistoryMutex, and returns the new average
	uint64 SetTelemetryAndGetAverageBandwidth(const FBandwidthMeasurementResult& Result, const uint64 CalculatedBytesPerSecond);

	// Apply any alterations to average throughput on case basis, maybe? Think platform needs
	void AugmentBandwidthMeasurement(uint64& MeasurementToAlterInBytes) const;

	// Manages measuring tools response after bandwidth measurement method has completed
	void HandleMethodDone(const FBandwidthMeasurementResult& Result);

	// Manages any cleanup the system needs when UWorld is terminated
	void HandleWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);

#if WITH_EDITOR
	void HandlePIEEnded(UGameInstance* GameInstance);
	FDelegateHandle PIEEndedHandle;
#endif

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

	// Method of the last recorded telemetry result, this selects the history to use for the snapshot.
	FName LastResultMethod;

	// Current measurement method for bandwidth
	IBandwidthMeasurementMethod* ActiveMethod = nullptr;

	// Mutex to keep data consistent across multiple potential thread executions
	mutable FTransactionallySafeCriticalSection HistoryMutex;

	// Role label set at initialization to determine if this system is running on a client or the DS
	BWMT::EBWMTProcessRole Role = BWMT::EBWMTProcessRole::Client;
	// Delegate handle to track cleanup from UWorld termination
	FDelegateHandle WorldCleanupHandle;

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
