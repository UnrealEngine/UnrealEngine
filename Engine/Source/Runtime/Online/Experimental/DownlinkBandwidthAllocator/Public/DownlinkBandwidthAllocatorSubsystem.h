// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Logging/LogMacros.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "DownlinkBandwidthManager.h"
#include "DownlinkBandwidthAllocatorInterface.h"

#include "DownlinkBandwidthAllocatorSubsystem.generated.h"

#define UE_API DOWNLINKBANDWIDTHALLOCATOR_API

class UPendingNetGame;

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthAllocator, Log, All);

/**
 * UDownlinkBandwidthAllocatorSubsystem
 * TODO: Replace wrapping behaviour with full implementation from DownlinkBandwidthManager.cpp
 *
 * Downlink Bandwidth Allocator subsystem for interacting 
 * and communicating the state of bandwdith allocation
 */
UCLASS(MinimalAPI)
class UDownlinkBandwidthAllocatorSubsystem : public UGameInstanceSubsystem 
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override final;
	UE_API virtual void Deinitialize() override final;
	//~ End USubsystem interface

	// Helper Function to allow subclasses the ability to manage Dynamic Config data
	UE_API void UpdateDynamicConfig(const FBandwidthAllocatorDynamicConfig& DynamicConfig, bool bAlsoUpdateDefinedConfig = false);

	// Check for whether orn ot client bandwidth is being measured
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

	// Resets the per-server state on the manager when the owning game instance starts to connect to a server
	void HandlePendingNetGameConnectionCreated(UPendingNetGame* PendingNetGame);

	// Called when this instance becomes the owner, after process-level allocator initialization has completed
	virtual void OnAllocatorInitialized() {}

	// Called when this instance releases ownership (handoff or final shutdown), if it had completed owner initialization.
	// Lets subclasses undo work done in OnAllocatorInitialized
	virtual void OnAllocatorDeinitialized() {}

private:
	// Lets this instance of the subsystem become the owner for the BA Interface and manager interactions
	void AcquireOwnership();

	// Releases this instance's ownership of the BA Interface and manager interactions
	void ReleaseOwnership();

	// Subsystem Initialization that needs to only occur once at the process level
	void InitializeProcessState(FDownlinkBandwidthAllocatorInterface* BAInterface);

	// Handles all the delegate bindings needed for the bandwidth interface and manager
	void BindManagerFunctionalityForInitialization();

	// Look up functionality for the subsystem that should take ownership during a handoff
	static UDownlinkBandwidthAllocatorSubsystem* FindSuccessor(const UDownlinkBandwidthAllocatorSubsystem* Excluding);

	// Removes the delayed-initialization listener, if any. Must not be called from inside the listener's own broadcast.
	static void UnbindInterfaceListener();

	// Delegate handle for tracking this instance's pre-tick handle
	FDelegateHandle PreTickHandle;

	// Delegate handle for this instance's FNetDelegates::OnPendingNetGameConnectionCreated binding
	FDelegateHandle PendingNetGameConnectionCreatedHandle;

	// Since PIE can potentially have multiple instances of the subsystem, this value denotes if this subsystem is the owner of the interface and manager interactions
	bool bIsOwner = false;

	// Tracks all instances made of the subsystem
	static TArray<TWeakObjectPtr<UDownlinkBandwidthAllocatorSubsystem>> RegisteredInstances;

	// The allocator drives process-wide singletons (manager + interface), so only one subsystem may own them.
	// With multiple GameInstances in a process (e.g. multi-client PIE) the first eligible GameInstance wins,
	// and ownership moves to a registered standby when the owner deinitializes.
	static TWeakObjectPtr<UDownlinkBandwidthAllocatorSubsystem> ActiveInstance;

	// Handle to track delayed initialization if the subsystem is waiting for the Allocator interface
	// owned by the process, not by an instance
	static FDelegateHandle InterfaceRegistrationHandle;

	// Denotes whether the process level initialization is complete
	static bool bProcessStateInitialized;
};

#undef UE_API
