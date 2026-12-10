// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// This header must only include Core headers.
// IoStoreOnDemand and Engine use it through PrivateIncludePathModuleNames or PublicIncludePathModuleNames, without linking DownlinkBandwidthAllocator.

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

namespace UE::BandwidthAllocatorInterface
{
	// Receives the service's allotment in Kbps, and whether the allocator is enforcing allotments.
	// When bIsEnforcing is false the service should drop any limit it took from earlier allotments.
	using FOnBandwidthUpdateCallback = TUniqueFunction<void(int32&& AllottedBandwidthKbps, bool bIsEnforcing)>;

	enum EBandwidthPriority : uint8
	{
		HighPriority = 0,
		MediumPriority = 1,
		LowPriority = 2,
		WhenAvailable = 3
	};

	enum EBandwidthDistributionPriorityState : uint8
	{
		InGameplay,
		IdleGameplay
	};

	// Callback used when EBandwidthDistributionPriorityState changes.
	using FOnPriorityStateChange = TFunction<void(EBandwidthDistributionPriorityState)>;

	// Conversion value for Kb to bytes
	constexpr int32 KilobitsToBytesConversionValue = 1000 / 8;

	// Smallest value to report back to services when bandwidth is being throttle for gameplay
	constexpr int32 MinimumEnforcementBandwidthKbps = 1;

	// The bandwidth limits and priorities a service registers with. Config presets can override each field per service.
	struct FBandwidthServiceConfig
	{
		// The allocator will not allocate more than this value for this service (upper limit)
		int32 BandwidthThrottleLimitInKbps = 0;

		// The allocator will allocate at least this value for this service (lower limit) - can cause oversubscription if too high
		int32 GuaranteedBandwidthInKbps = 0;

		// The priority to use when the client is considered in active gameplay
		EBandwidthPriority InGameplayPriority = EBandwidthPriority::WhenAvailable;

		// The priority to use when the client is considered to be out of gameplay (e.g FrontEnd)
		EBandwidthPriority IdleGameplayPriority = EBandwidthPriority::WhenAvailable;
	};

	// Signup data for InitiateAllocatorSignup. SetServiceCallback provides the allocation callback.
	struct FBandwidthServiceInitialData
	{
		FString ServiceName;
		bool bActiveConnection = false;
		FBandwidthServiceConfig Config;
	};
}

/**
 * Modular feature that services use to receive downlink bandwidth allocations.
 * UDownlinkBandwidthAllocatorSubsystem implements it and registers itself for its lifetime.
 * Calls made while the allocator is inactive, such as between PIE sessions, are queued (signups and callbacks) or ignored (everything else).
 */
class IDownlinkBandwidthAllocatorInterface : public IModularFeature
{
public:
	static FName GetModularFeatureName()
	{
		static const FName FeatureName(TEXT("DownlinkBandwidthAllocatorInterface"));
		return FeatureName;
	}

	// Returns the registered allocator, or nullptr if none is registered. Takes the modular feature lock, which guards a map shared by every feature.
	// Callbacks should use the allocator pointer captured when they were registered, as this function uses the FScopedLockModularFeatureList which may be locked in the opposite order relative to the Subsystem Mutex.
	static IDownlinkBandwidthAllocatorInterface* GetInterface()
	{
		IModularFeatures::FScopedLockModularFeatureList ScopedLock;
		return static_cast<IDownlinkBandwidthAllocatorInterface*>(IModularFeatures::Get().GetModularFeatureImplementation(GetModularFeatureName(), 0));
	}

	// Calls Callback for every modular feature registration. The callback runs under the modular feature lock and must filter on GetModularFeatureName().
	// The template lets translation units include this header without instantiating the delegate binding.
	template <typename = void>
	static FDelegateHandle ListenForInterfaceCreation(TFunction<void(const FName&, IModularFeature*)> Callback)
	{
		if (!Callback.IsSet())
		{
			return FDelegateHandle();
		}

		return IModularFeatures::Get().OnModularFeatureRegistered().AddLambda(
			[ExternalCallback = MoveTemp(Callback)](const FName& FeatureName, IModularFeature* InFeature) mutable
			{
				ExternalCallback(FeatureName, InFeature);
			});
	}

	static void UnBindFromInterfaceCreationCheck(FDelegateHandle Handle)
	{
		if (!Handle.IsValid())
		{
			return;
		}

		IModularFeatures::FScopedLockModularFeatureList ScopedLock;
		IModularFeatures::Get().OnModularFeatureRegistered().Remove(Handle);
	}

	virtual ~IDownlinkBandwidthAllocatorInterface() = default;

	// Registers a service, or refreshes the config of a registered one. This does not need to be called if the service is listed in UDownlinkBandwidthServiceConfig.
	virtual void InitiateAllocatorSignup(UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData&& ServiceData) = 0;

	// Sets the callback that receives the service's allocation. Held until the service is registered.
	// When enforcement turns off, the callback runs once with bIsEnforcing false, and then stays silent until enforcement turns back on.
	virtual void SetServiceCallback(const FString& ServiceName, UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&& AllocationCallback) = 0;

	// Updates the active state for the provided service on the Allocator
	virtual void ChangeServiceActiveState(const FString& ServiceName, bool bEnableServiceAllocation) = 0;

	// Updates the BandwidthThrottleLimitInKbps for the provided service on the Allocator
	virtual void ChangeServiceBandwidthThrottleLimit(const FString& ServiceName, int32 NewThrottleLimitInKbps) = 0;

	// Updates the GuaranteedBandwidthInKbps for the provided service on the Allocator
	virtual void ChangeServiceGuaranteedBandwidth(const FString& ServiceName, int32 NewGuaranteedBandwidthInKbps) = 0;

	// Updates the InGameplayPriority for the provided service on the Allocator
	virtual void ChangeServiceInGameplayPriority(const FString& ServiceName, UE::BandwidthAllocatorInterface::EBandwidthPriority NewInGameplayAllocationPriority) = 0;

	// Updates the IdleGameplayPriority for the provided service on the Allocator
	virtual void ChangeServiceIdleGameplayPriority(const FString& ServiceName, UE::BandwidthAllocatorInterface::EBandwidthPriority NewIdleGameplayAllocationPriority) = 0;

	// Callback to alert services when the internal Allocator state has changed
	virtual FDelegateHandle ListenToAllocatorStateChange(UE::BandwidthAllocatorInterface::FOnPriorityStateChange&& Callback) = 0;

	virtual void UnBindFromAllocatorStateChange(FDelegateHandle Handle) = 0;

	// Removes a service and any pending callback. InitiateAllocatorSignup is needed if the service needs to receive future allocations.
	virtual void UnregisterFromBandwidthAllocator(const FString& ServiceName) = 0;

	// Binds a listener for allocator readiness. Fires true immediately if the allocator is already ready, and false when it shuts down.
	virtual FDelegateHandle IsBandwidthAllocatorReady(TFunction<void(const bool)> Callback) = 0;

	virtual void UnBindFromAllocatorIsReady(FDelegateHandle Handle) = 0;

	// Passes a service's bandwidth utilization, in kilobits per second, to the allocator
	virtual void ReportBandwidthUtilizationKbps(const FString& ServiceName, int32 BandwidthUsedKbps) = 0;

	// Updates the allocator's error tracking
	virtual void TrackAllocatorErrors() = 0;

	// Check for whether or not the allocator is utilizing additional gameplay bandwidth protections
	virtual bool IsUsingGameplayPrioritization() const = 0;

	// Check whether the allocator enforces its allocations (Enforced) or only computes them (DarkLaunch)
	virtual bool IsEnforcingAllocations() const = 0;

	// Check if service is still registered with bandwidth allocator
	virtual bool IsServiceCurrentlyRegistered(const FString& ServiceName) const = 0;

	// Returns the FPlatformTime::Seconds timestamp of the last completed bandwidth measurement, or 0 if none is available
	virtual double GetLastCompletedBandwidthMeasurementTimeSec() const = 0;
};
