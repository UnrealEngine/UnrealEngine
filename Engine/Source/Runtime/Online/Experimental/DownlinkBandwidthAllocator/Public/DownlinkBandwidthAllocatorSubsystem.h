// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Logging/LogMacros.h"
#include "Subsystems/EngineSubsystem.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "DownlinkBandwidthManager.h"
#include "DownlinkBandwidthAllocatorInterface.h"

#include "DownlinkBandwidthAllocatorSubsystem.generated.h"

#define UE_API DOWNLINKBANDWIDTHALLOCATOR_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthAllocator, Log, All);

class UGameInstance;

/**
 * UDownlinkBandwidthAllocatorSubsystem
 *
 * Downlink Bandwidth Allocator subsystem for interacting 
 * and communicating the state of bandwidth allocation, 
 * that exists for the length of application runtime.
 */
UCLASS(MinimalAPI)
class UDownlinkBandwidthAllocatorSubsystem : public UEngineSubsystem 
{
	GENERATED_BODY()

public:
	// Returns the allocator for a client world, or nullptr for a dedicated server world, matching the old per-game-instance lookup
	UE_API static UDownlinkBandwidthAllocatorSubsystem* Get(const UWorld* World);

	template <typename DerivedClass>
	static DerivedClass* Get(const UWorld* World)
	{
		static_assert(TIsDerivedFrom<DerivedClass, UDownlinkBandwidthAllocatorSubsystem>::Value, "DerivedClass must derive from UDownlinkBandwidthAllocatorSubsystem");
		return Cast<DerivedClass>(Get(World));
	}

	//~ Begin USubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override final;
	UE_API virtual void Deinitialize() override final;
	//~ End USubsystem interface

	// Helper Function to allow subclasses the ability to manage Dynamic Config data
	UE_API void UpdateDynamicConfig(const FBandwidthAllocatorDynamicConfig& DynamicConfig, bool bAlsoUpdateDefinedConfig = false);

	// Check for whether or not client bandwidth is being measured
	UE_API bool IsBandwidthMeasurementInProgress() const;

	// Retrieve the timestamp for the last available measurement, or 0 if none are available
	UE_API double GetLastCompletedBandwidthMeasurementTimeSec() const;

	// Requests a new bandwidth measurement
	UE_API void RequestBandwidthMeasurement();

	// Lets gameplay systems record gameplay performance scoring
	UE_API void RecordGameplayBandwidthProtectionScoring(const UE::BandwidthManager::FGameplayBandwidthProtectionScoring& NewGameplayBandwidthScoring);

	// Acts as the trigger point for allocation state transition
	UE_API void SetDistributionGameplayState(UE::BandwidthManager::EBandwidthDistributionPriorityState State);

	// Retrieves a copy of Telemetry data
	UE_API FBandwidthAllocatorTelemetry GetTelemetrySnapshot() const;

	// Resets accumulated telemetry counters (called after analytics flush)
	UE_API void ResetTelemetryCounters();

	// Retrieves an array of current service telemetry data
	UE_API TArray<FBandwidthServiceSnapshot> GetServiceSnapshots() const;

	// Exposed Reset for testing structures
	UE_API void ResetInternalState();

	// Returns the number of registered services (for telemetry A/B population flags)
	UE_API int32 GetNumRegisteredServices() const;

	// Exposed Tick for testing cleanup
	UE_API void Tick();

protected:
	// Queries for the local player controller and sets the reserved gameplay bandwidth for BA
	void SetReservedGameplayBandwidthCap();

	// Runs once for each activation, after process-level allocator initialization has completed.
	// In the editor that is once per PIE session, in a client it is once per process.
	virtual void OnAllocatorInitialized() {}

	// Runs once for each activation. In the editor that is once per PIE session, in a client it is once per process.
	virtual void OnAllocatorDeinitialized() {}

	// Response on game instance start for child classes 
	virtual void OnClientGameInstanceStarted(UGameInstance* GameInstance) {}

private:
	// Subsystem Initialization that needs to only occur once at the process level
	void InitializeProcessState(FDownlinkBandwidthAllocatorInterface* BAInterface);

	// Handles all the delegate bindings needed for the bandwidth interface and manager
	void BindManagerFunctionalityForInitialization();

	// Removes the delayed-initialization listener, if any. Must not be called from inside the listener's own broadcast.
	void UnbindInterfaceListener();

	// Handles the activation logic for the subsystem once PIE has initiated or a client has initialized
	void ActivateAllocator();

	// Handles the teardown logic meant to mirror the cases present for activation
	void DeactivateAllocator();

	// Subsystem responses to BA Interface Registration
	void HandleInterfaceRegistered();

	// Handles the second half of activation for the subsystem when the BA Interface is ready
	void CompleteActivation(FDownlinkBandwidthAllocatorInterface* BAInterface);

	// Wrapper to call OnClientGameInstanceStarted when the game instance is not a dedicated server
	void HandleGameInstanceStarted(UGameInstance* GameInstance);

	// Delegate handle for tracking this instance's pre-tick handle
	FDelegateHandle PreTickHandle;

	// Handle to track delayed initialization if the subsystem is waiting for the Allocator interface
	// owned by the process, not by an instance
	FDelegateHandle InterfaceRegistrationHandle;

	// Handle to track GameInstance start binding for OnClientGameInstanceStarted
	FDelegateHandle GameInstanceStartHandle;

	// Denotes whether the process level initialization is complete
	bool bProcessStateInitialized = false;

	// Manages whether the subsystem has been activated to prevent duplicate activation and tear down
	bool bAllocatorActive = false;

	// members used to handle PIE edge cases
#if WITH_EDITOR
	void HandlePIEStarted(UGameInstance* GameInstance);
	void HandleEndPlayMap();

	FDelegateHandle PIEStartedHandle;
	FDelegateHandle EndPlayMapHandle;
#endif //WITH_EDITOR
};

#undef UE_API
