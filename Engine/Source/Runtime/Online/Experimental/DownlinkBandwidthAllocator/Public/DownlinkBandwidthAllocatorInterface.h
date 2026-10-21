// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Containers/Queue.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "DownlinkBandwidthAllocatorModule.h"

#define UE_API DOWNLINKBANDWIDTHALLOCATOR_API 

// Forward Declared for friends
class UDownlinkBandwidthServiceConfig;
class UDownlinkBandwidthAllocatorSubsystem;

namespace UE::BandwidthAllocatorInterface
{
	// Usage for this callback will receive a parameter in Kbps
	using FOnBandwidthUpdateCallback = TUniqueFunction<void(int32&&)>;

	enum EBandwidthDistributionPriorityState : uint8
	{
		InGameplay,
		IdleGameplay
	};

	// Callback used when EBandwidthDistributionPriorityState changes.
	using FOnPriorityStateChange = TFunction<void(EBandwidthDistributionPriorityState)>;

	enum EBandwidthPriority : uint8
	{
		HighPriority = 0,
		MediumPriority = 1,
		LowPriority = 2,
		WhenAvailable = 3
	};

	// Structure that is a collection of networking performance data to score and determine if additional gameplay padding is needed
	struct FGameplayBandwidthProtectionScoring
	{
		float PacketLossProportion = 0.0f;
		float BaselinePingMS = 0.0f;
		float AveragePingVarianceMS = 0.0f;
	};

	// Service Configuration Data structure
	struct FBandwidthServiceInitialData
	{
	public:
		FBandwidthServiceInitialData() {};
		~FBandwidthServiceInitialData() {};

		FBandwidthServiceInitialData& operator=(FBandwidthServiceInitialData&&) = default;

		FBandwidthServiceInitialData(const FBandwidthServiceInitialData& Copyable) = delete;

		FBandwidthServiceInitialData(const FBandwidthServiceInitialData&& Movable)
			: ServiceName(Movable.ServiceName),
			bActiveConnection(Movable.bActiveConnection),
			BandwidthThrottleLimitInKbps(Movable.BandwidthThrottleLimitInKbps),
			GuaranteedBandwidthInKbps(Movable.GuaranteedBandwidthInKbps),
			InGameplayPriority(Movable.InGameplayPriority),
			IdleGameplayPriority(Movable.IdleGameplayPriority),
			OnBandwidthUpdate(MoveTemp(Movable.OnBandwidthUpdate))
		{
		};

		FString ServiceName;
		bool bActiveConnection = false;

		// The manager will prefer the minimum between this and the distributed bandwidth, 
		// and is intended for usage with items such as write protection.
		int32 BandwidthThrottleLimitInKbps = 0;

		// This will be preferred over the distributed bandwidth, if the distribution 
		// is too low and if the bandwidth is available. Can lead to starvation.
		int32 GuaranteedBandwidthInKbps = 0;

		// The priority to use when the client is considered in active gameplay
		UE::BandwidthAllocatorInterface::EBandwidthPriority InGameplayPriority = UE::BandwidthAllocatorInterface::EBandwidthPriority::WhenAvailable;

		// The priority to use when the client is considered in less active gameplay
		UE::BandwidthAllocatorInterface::EBandwidthPriority IdleGameplayPriority = UE::BandwidthAllocatorInterface::EBandwidthPriority::WhenAvailable;

		/** Callback for subscriber to handle the new allotment, reported back in Kbps. Owned by value so the TUniqueFunction's captured state remains valid for the lifetime of this service entry. */
		mutable UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback OnBandwidthUpdate;
	};

	// Name for interface lookup
	static const FName BAModularFeatureInterfaceName = FName("DownlinkBandwidthAllocatorInterface");

	// Smallest value to report back to services when bandwidth is being throttle for gameplay
	constexpr int32 MinimumEnforcementBandwidthKbps = 1;

	// Conversion value for Kb to bytes
	constexpr int32 KilobitsToBytesConversionValue = 1000 / 8;

	/// Intermediary Communicating Delegates
	//
	// Delegate Types Meant to Communicate from a Service to the Allocator
	DECLARE_DELEGATE(FOnErrorTracking);
	DECLARE_DELEGATE_RetVal(bool, FOnUsingGameplayPrioritizationCheck);
	DECLARE_DELEGATE_RetVal(double, FOnRequestLastBandwidthMeasurementTime);
	DECLARE_DELEGATE_OneParam(FOnBandwidthAllocatorInitializeSignup, FBandwidthServiceInitialData&);
	DECLARE_DELEGATE_OneParam(FOnBandwidthAllocatorDeregistration, const FString&);
	DECLARE_DELEGATE_RetVal_OneParam(bool, FOnCheckServiceRegistration, const FString&);
	DECLARE_DELEGATE_TwoParams(FOnBandwidthAllocatorCallbackSignup, const FString&, FOnBandwidthUpdateCallback&&);
	DECLARE_DELEGATE_TwoParams(FOnServiceActiveStateUpdate, const FString&, const bool&);
	DECLARE_DELEGATE_TwoParams(FOnServiceBandwidthThrottleChange, const FString&, const int32&);
	DECLARE_DELEGATE_TwoParams(FOnServiceGuaranteedBandwidthChange, const FString&, const int32&);
	DECLARE_DELEGATE_TwoParams(FOnServiceGameplayPriorityChange, const FString&, const EBandwidthPriority&);
	DECLARE_DELEGATE_TwoParams(FOnServiceIdlePriorityChange, const FString&, const EBandwidthPriority&);
	DECLARE_DELEGATE_TwoParams(FOnReportServiceBandwidthUtilization, const FString&, const int32&);

	// Delegate Types Meant to Communicate from the Allocator out to Services
	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FOnBandwidthAllocatorStateChange, EBandwidthDistributionPriorityState);
	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FOnBandwidthAllocatorIsReady, const bool);
}

class FDownlinkBandwidthAllocatorInterface : public IModularFeature
{
public:
	// Functions for Services
	FDownlinkBandwidthAllocatorInterface()
	{
		OnTrackErrors = MakeShared<UE::BandwidthAllocatorInterface::FOnErrorTracking>();
		OnServiceReportsBandwidthUtilization = MakeShared<UE::BandwidthAllocatorInterface::FOnReportServiceBandwidthUtilization>();
	}

	// Access point to begin interacting with the interface
	static FDownlinkBandwidthAllocatorInterface* GetInterface()
	{
		return static_cast<FDownlinkBandwidthAllocatorInterface*>(IModularFeatures::Get().GetModularFeatureImplementation(UE::BandwidthAllocatorInterface::BAModularFeatureInterfaceName, 0));
	};

	// Delegate for getting the interface as soon as the module manager has made it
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
		IModularFeatures::Get().OnModularFeatureRegistered().Remove(Handle);
	}

	// Passes Service Config Data through to the Allocator. This does not need to be called if Config Data was established via INI
	void InitiateAllocatorSignup(UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData& ServiceData)
	{
		// thread safe execution
		UE::BandwidthAllocatorInterface::FOnBandwidthAllocatorInitializeSignup Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnAllocatorSignup;
		}

		if (!Local.IsBound())
		{
			// Allocator not ready: queue alongside config signups so PerformAllocatorSignupFromQueue registers it
			ServiceSignupQueue.Enqueue(MoveTemp(ServiceData));
			return;
		}

		const FString ServiceName = ServiceData.ServiceName;
		Local.Execute(ServiceData);
		FlushPendingServiceCallback(ServiceName);
	}

	// Passes callback to Allocator for Services to update when bandwidth is allocated or changed
	void SetServiceCallback(const FString& ServiceName, UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&& AllocationCallback)
	{
		// thread safe execution
		UE::BandwidthAllocatorInterface::FOnBandwidthAllocatorCallbackSignup Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnServiceCallbackSignup;
		}

		// Allocator not bound or service not registered yet: hold the callback until the service is signed up
		if (!Local.IsBound() || !IsServiceCurrentlyRegistered(ServiceName))
		{
			UE::TScopeLock Lock(DelegateLock);
			PendingServiceCallbacks.Add(ServiceName, MoveTemp(AllocationCallback));
			return;
		}

		Local.Execute(ServiceName, MoveTemp(AllocationCallback));
	}

	// Updates the active state for the provided service on the Allocator
	void ChangeServiceActiveState(const FString& ServiceName, const bool& bEnableServiceAllocation)
	{
		// thread safe execution
		UE::BandwidthAllocatorInterface::FOnServiceActiveStateUpdate Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnServiceActiveStateUpdate;
		}

		Local.ExecuteIfBound(ServiceName, bEnableServiceAllocation);
	}

	// Updates the BandwidthThrottleLimitInKbps for the provided service on the Allocator
	void ChangeServiceBandwidthThrottleLimit(const FString& ServiceName, const int32& NewThrottleLimitInKbps)
	{
		// thread safe execution
		UE::BandwidthAllocatorInterface::FOnServiceBandwidthThrottleChange Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnServiceBandwidthThrottleLimitChange;
		}

		Local.ExecuteIfBound(ServiceName, NewThrottleLimitInKbps);
	}

	// Updates the GuaranteedBandwidthInKbps for the provided service on the Allocator
	void ChangeServiceGuaranteedBandwidth(const FString& ServiceName, const int32& NewGuaranteedBandwidthInKbps)
	{
		// thread safe execution
		UE::BandwidthAllocatorInterface::FOnServiceGuaranteedBandwidthChange Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnServiceGuaranteedBandwidthChange;
		}

		Local.ExecuteIfBound(ServiceName, NewGuaranteedBandwidthInKbps);
	}

	// Updates the InGameplayPriority for the provided service on the Allocator
	void ChangeServiceInGameplayPriority(const FString& ServiceName, const UE::BandwidthAllocatorInterface::EBandwidthPriority& NewInGameplayAllocationPriority)
	{
		// thread safe execution
		UE::BandwidthAllocatorInterface::FOnServiceGameplayPriorityChange Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnServiceGameplayPriorityChange;
		}

		Local.ExecuteIfBound(ServiceName, NewInGameplayAllocationPriority);
	}

	// Updates the IdleGameplayPriority for the provided service on the Allocator
	void ChangeServiceIdleGameplayPriority(const FString& ServiceName, const UE::BandwidthAllocatorInterface::EBandwidthPriority& NewIdleGameplayAllocationPriority)
	{
		// thread safe execution
		UE::BandwidthAllocatorInterface::FOnServiceIdlePriorityChange Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnServiceIdlePriorityChange;
		}

		Local.ExecuteIfBound(ServiceName, NewIdleGameplayAllocationPriority);
	}

	// Callback to alert services when the internal Allocator state has changed
	FDelegateHandle ListenToAllocatorStateChange(UE::BandwidthAllocatorInterface::FOnPriorityStateChange&& Callback)
	{
		if (!Callback.IsSet())
		{
			return FDelegateHandle();
		}

		return OnAllocatorStateChange.AddLambda([ExternalCallback = MoveTemp(Callback)](UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState NewPriorityState) mutable
			{
				ExternalCallback(NewPriorityState);
			});
	}

	void UnBindFromAllocatorStateChange(FDelegateHandle Handle)
	{
		OnAllocatorStateChange.Remove(Handle);
	}

	// Removes a Service from the Allocator's distribution tracking, InitiateAllocatorSignup will need to be used if the service needs to recieve future allocations
	void UnregisterFromBandwidthAllocator(const FString& ServiceName)
	{
		{
			UE::TScopeLock Lock(DelegateLock);
			PendingServiceCallbacks.Remove(ServiceName);
		}

		// thread safe execution
		UE::BandwidthAllocatorInterface::FOnBandwidthAllocatorDeregistration Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnServiceDeregistration;
		}

		Local.ExecuteIfBound(ServiceName);
	}

	// Allows services to have a callback to check when their allocation is ready
	FDelegateHandle IsBandwidthAllocatorReady(TFunction<void(const bool)> Callback)
	{
		if (!Callback.IsSet())
		{
			return FDelegateHandle();
		}

		// Shared between the bound listener and the immediate path below so only one of them fires for a given ready transition
		struct FReadyListenerState
		{
			TFunction<void(const bool)> Callback;
			std::atomic<bool> bFiredReady = false;
		};

		TSharedRef<FReadyListenerState> State = MakeShared<FReadyListenerState>();
		State->Callback = MoveTemp(Callback);

		// Bind first so a Notify that lands after our flag check below is guaranteed to see this listener
		FDelegateHandle ServiceHandle = OnAllocatorReadyCheck.AddLambda([State](const bool bReadyState)
			{
				if (bReadyState)
				{
					if (!State->bFiredReady.exchange(true))
					{
						State->Callback(true);
					}
				}
				else
				{
					// Allow a later ready transition to fire again
					State->bFiredReady.store(false);
					State->Callback(false);
				}
			});

		// In the event the allocator was already ready before we bound, fire now unless the broadcast beat us to it
		if (bBandwidthAllocatorIsReady.load() && !State->bFiredReady.exchange(true))
		{
			State->Callback(true);
		}

		return ServiceHandle;
	}

	void UnBindFromAllocatorIsReady(FDelegateHandle Handle)
	{
		OnAllocatorReadyCheck.Remove(Handle);
	}

	// Passes bandwidth utilization value for a service back up to the allocator
	void ReportBackBandwidthUtilization(const FString& ServiceName, const int32& BandwidthUsedInKbps)
	{
		// thread safe execution
		TSharedPtr<UE::BandwidthAllocatorInterface::FOnReportServiceBandwidthUtilization> Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnServiceReportsBandwidthUtilization;
		}

		if (Local.IsValid())
		{
			Local.Get()->ExecuteIfBound(ServiceName, BandwidthUsedInKbps);
		}
	}

	// Updates the allocator's error tracking
	void TrackAllocatorErrors()
	{
		// thread safe execution
		TSharedPtr<UE::BandwidthAllocatorInterface::FOnErrorTracking> Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnTrackErrors;
		}

		if (Local.IsValid())
		{
			Local.Get()->ExecuteIfBound();
		}
	}

	// Check for whether or not the allocator is utilizing additional gameplay bandwidth protections
	bool IsUsingGameplayPrioritization()
	{
		// thread safe execution
		UE::BandwidthAllocatorInterface::FOnUsingGameplayPrioritizationCheck Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnGamplayPrioritizationCheck;
		}

		return Local.IsBound() ? Local.Execute() : false;
	}

	// Check if service is still registered with bandwidth allocator
	bool IsServiceCurrentlyRegistered(const FString& ServiceName)
	{
		// thread safe execution
		TSharedPtr<UE::BandwidthAllocatorInterface::FOnCheckServiceRegistration> Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnCheckServiceRegistration;
		}

		if (Local.IsValid())
		{
			return Local.Get()->IsBound() ? Local.Get()->Execute(ServiceName) : false;
		}
		else
		{
			// If OnCheckServiceRegistrationwas never bound, then the subssystem never initialized and the service would not be registered correctly
			return false;
		}
	}

	// Interface access to acquire bandwidth measurement time if access to the subsystem is not valid
	double GetLastCompletedBandwidthMeasurementTimeSec()
	{
		// thread safe execution
		UE::BandwidthAllocatorInterface::FOnRequestLastBandwidthMeasurementTime Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnRequestLastBandwidthMeasurementTime;
		}

		return Local.IsBound() ? Local.Execute() : false;
	}

protected:
	// Functions for internal use

	// Takes Initial Config Data and prepares it for when Allocator is ready for setup
	void AddToSignupQueueFromConfig(UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData& NewSignup)
	{
		ServiceSignupQueue.Enqueue(MoveTemp(NewSignup));
	};

	// Bind for Allocator to read off Queue'd Config Data
	void BindToAllocatorSignup(TFunction<void(UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData&)> Callback)
	{
		UE::TScopeLock Lock(DelegateLock);
		OnAllocatorSignup.BindLambda(Callback);
	}

	// Cycles through the established Queue of Config Data and passes it to the allocator
	void PerformAllocatorSignupFromQueue()
	{
		// thread safe execution
		UE::BandwidthAllocatorInterface::FOnBandwidthAllocatorInitializeSignup Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			Local = OnAllocatorSignup;
		}

		// Allocator not bound (before first init or between sessions): keep queued signups for the next init
		if (!Local.IsBound())
		{
			return;
		}

		// Collapse duplicate signups (PostReloadConfig fires per reloaded property) keeping the most recent entry per service
		TArray<UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData> PendingSignups;
		TMap<FString, int32> SignupIndexByName;
		UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData ServiceSignupData;
		while (ServiceSignupQueue.Dequeue(ServiceSignupData))
		{
			if (int32* ExistingIndex = SignupIndexByName.Find(ServiceSignupData.ServiceName))
			{
				PendingSignups[*ExistingIndex] = MoveTemp(ServiceSignupData);
			}
			else
			{
				SignupIndexByName.Add(ServiceSignupData.ServiceName, PendingSignups.Add(MoveTemp(ServiceSignupData)));
			}
		}

		for (UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData& Signup : PendingSignups)
		{
			Local.Execute(Signup);
			FlushPendingServiceCallback(Signup.ServiceName);
		}
	}

	// Bind for Allocator to recieve service's allocation update callback for dispersal
	void BindToBandwidthUpdateAssignment(TFunction<void(const FString&, UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&&)> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}

		UE::TScopeLock Lock(DelegateLock);

		OnServiceCallbackSignup.BindLambda([BoundAllocatorCallback = MoveTemp(Callback)](const FString& ServiceName, UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&& ExternalUpdateCallback) mutable
			{
				BoundAllocatorCallback(ServiceName, MoveTemp(ExternalUpdateCallback));
			});
	}

	// Bind for the Allocator to update internal service data when a service updates it's active state
	void ListenForServiceActiveStateUpdate(TFunction<void(const FString&, const bool&)> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}

		UE::TScopeLock Lock(DelegateLock);

		OnServiceActiveStateUpdate.BindLambda([BoundAllocatorCallback = MoveTemp(Callback)](const FString& ServiceName, const bool& bActiveState) mutable
			{
				BoundAllocatorCallback(ServiceName, bActiveState);
			});
	}

	// Bind for the Allocator to update internal service data when a service updates it's BandwidthThrottleLimitInKbps
	void ListenForServiceBandwidthThrottleLimitUpdate(TFunction<void(const FString&, const int32&)> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}

		UE::TScopeLock Lock(DelegateLock);

		OnServiceBandwidthThrottleLimitChange.BindLambda([BoundAllocatorCallback = MoveTemp(Callback)](const FString& ServiceName, const int32& ThrottleLimitKbps) mutable
			{
				BoundAllocatorCallback(ServiceName, ThrottleLimitKbps);
			});
	}

	// Bind for the Allocator to update internal service data when a service updates it's GuaranteedBandwidthInKbps
	void ListenForServiceGuaranteedBandwidthUpdate(TFunction<void(const FString&, const int32&)> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}

		UE::TScopeLock Lock(DelegateLock);

		OnServiceGuaranteedBandwidthChange.BindLambda([BoundAllocatorCallback = MoveTemp(Callback)](const FString& ServiceName, const int32& GuaranteedBandwidthKbps) mutable
			{
				BoundAllocatorCallback(ServiceName, GuaranteedBandwidthKbps);
			});
	}

	// Bind for the Allocator to update internal service data when a service updates it's InGameplayPriority
	void ListenForServiceInGameplayPriorityUpdate(TFunction<void(const FString&, const UE::BandwidthAllocatorInterface::EBandwidthPriority&)> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}

		UE::TScopeLock Lock(DelegateLock);

		OnServiceGameplayPriorityChange.BindLambda([BoundAllocatorCallback = MoveTemp(Callback)](const FString& ServiceName, const UE::BandwidthAllocatorInterface::EBandwidthPriority& NewGameplayPriority) mutable
			{
				BoundAllocatorCallback(ServiceName, NewGameplayPriority);
			});
	}

	// Bind for the Allocator to update internal service data when a service updates it's IdleGameplayPriority
	void ListenForServiceIdleGameplayPriorityUpdate(TFunction<void(const FString&, const UE::BandwidthAllocatorInterface::EBandwidthPriority&)> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}

		UE::TScopeLock Lock(DelegateLock);

		OnServiceIdlePriorityChange.BindLambda([BoundAllocatorCallback = MoveTemp(Callback)](const FString& ServiceName, const UE::BandwidthAllocatorInterface::EBandwidthPriority& NewIdlePriority) mutable
			{
				BoundAllocatorCallback(ServiceName, NewIdlePriority);
			});
	}

	// Allows the Allocator to alert services when it changes it's priority state
	void OnChangeAllocatorStateChange(UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState NewPriorityState)
	{
		OnAllocatorStateChange.Broadcast(NewPriorityState);
	}

	// Bind for the Allocator to Remove a service upon it's request
	void ListenForServiceDeregistration(TFunction<void(const FString&)> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}

		UE::TScopeLock Lock(DelegateLock);

		OnServiceDeregistration.BindLambda([BoundAllocatorCallback = MoveTemp(Callback)](const FString& ServiceName) mutable
			{
				BoundAllocatorCallback(ServiceName);
			});
	}

	// Let's the Allocator notify services when it is ready to allocate bandwdith to it
	void NotifyBandwidthAllocatorHasInitialized(const bool bIsReady)
	{
		bBandwidthAllocatorIsReady.store(bIsReady);
		OnAllocatorReadyCheck.Broadcast(bIsReady);
	}

	// Bind for the Allocator to record individual service bandwidth utilization
	void ListenForServiceBandwidthUtilization(TFunction<void(const FString&, const int32&)> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}

		TSharedRef<UE::BandwidthAllocatorInterface::FOnReportServiceBandwidthUtilization> New = MakeShared<UE::BandwidthAllocatorInterface::FOnReportServiceBandwidthUtilization>();
		New->BindLambda([BoundAllocatorCallback = MoveTemp(Callback)](const FString& ServiceName, const int32& BandwidthInKbps) mutable
			{
				BoundAllocatorCallback(ServiceName, BandwidthInKbps);
			});

		UE::TScopeLock Lock(DelegateLock);
		OnServiceReportsBandwidthUtilization = New;
	}

	// Sets a callback for the allocator to update its error tracking on request
	void BindAllocatorErrorTracking(TFunction<void()> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}

		TSharedRef<UE::BandwidthAllocatorInterface::FOnErrorTracking> New = MakeShared<UE::BandwidthAllocatorInterface::FOnErrorTracking>();
		New->BindLambda([BoundAllocatorCallback = MoveTemp(Callback)]() mutable { BoundAllocatorCallback(); });

		UE::TScopeLock Lock(DelegateLock);
		OnTrackErrors = New;
	}

	// Bind to let setup allocator provide feedback on gameplay prioritization state
	void BindToGameplayPrioritizationCheck(TFunction<bool()> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}

		UE::TScopeLock Lock(DelegateLock);

		OnGamplayPrioritizationCheck.BindLambda([BoundAllocatorCallback = MoveTemp(Callback)]() mutable
			{
				return BoundAllocatorCallback();
			});
	}

	// Bind to let setup allocator provide a non-gameinstance dependent entry point to query bandwidth measuremnt time
	void BindToRequestLastBandwidthMeasurementTime(TFunction<double()> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}

		UE::TScopeLock Lock(DelegateLock);

		OnRequestLastBandwidthMeasurementTime.BindLambda([BoundAllocatorCallback = MoveTemp(Callback)]() mutable
			{
				return BoundAllocatorCallback();
			});
	}

	// Bind to let setup allocator provide feedback on service registration checks
	void BindToCheckServiceRegistration(TFunction<bool(const FString&)> Callback)
	{
		if (!Callback.IsSet())
		{
			return;
		}


		TSharedRef<UE::BandwidthAllocatorInterface::FOnCheckServiceRegistration> New = MakeShared<UE::BandwidthAllocatorInterface::FOnCheckServiceRegistration>();
		New->BindLambda([BoundAllocatorCallback = MoveTemp(Callback)](const FString& ServiceName) mutable
			{
				return BoundAllocatorCallback(ServiceName);
			});

		UE::TScopeLock Lock(DelegateLock);
		OnCheckServiceRegistration = New;
	}

	// Delivers a callback that arrived before its service was registered
	void FlushPendingServiceCallback(const FString& ServiceName)
	{
		UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback Pending;
		UE::BandwidthAllocatorInterface::FOnBandwidthAllocatorCallbackSignup Local;
		{
			UE::TScopeLock Lock(DelegateLock);
			if (!OnServiceCallbackSignup.IsBound() || !PendingServiceCallbacks.RemoveAndCopyValue(ServiceName, Pending))
			{
				return;
			}
			Local = OnServiceCallbackSignup;
		}
		Local.Execute(ServiceName, MoveTemp(Pending));
	}

	// Unbinds allocator-side handlers so service calls stop reaching a shut-down allocator. Service listeners are preserved.
	void ClearAllocatorBindings()
	{
		UE::TScopeLock Lock(DelegateLock);
		OnTrackErrors.Reset();
		OnRequestLastBandwidthMeasurementTime.Unbind();
		OnGamplayPrioritizationCheck.Unbind();
		OnCheckServiceRegistration.Reset();
		OnAllocatorSignup.Unbind();
		OnServiceCallbackSignup.Unbind();
		OnServiceActiveStateUpdate.Unbind();
		OnServiceBandwidthThrottleLimitChange.Unbind();
		OnServiceGuaranteedBandwidthChange.Unbind();
		OnServiceGameplayPriorityChange.Unbind();
		OnServiceIdlePriorityChange.Unbind();
		OnServiceDeregistration.Unbind();
		OnServiceReportsBandwidthUtilization.Reset();
	}

	// Full clear, for when the interface itself is going away
	void ClearDelegatesForShutdown()
	{
		ClearAllocatorBindings();

		// TS multicast delegates guard themselves; clearing outside DelegateLock avoids a lock-order inversion with Broadcast
		OnAllocatorStateChange.Clear();
		OnAllocatorReadyCheck.Clear();
	}

private:
	TQueue<UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData, EQueueMode::Mpsc> ServiceSignupQueue;

	TMap<FString, UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback> PendingServiceCallbacks;

	TSharedPtr<UE::BandwidthAllocatorInterface::FOnErrorTracking> OnTrackErrors;

	UE::BandwidthAllocatorInterface::FOnUsingGameplayPrioritizationCheck OnGamplayPrioritizationCheck;

	UE::BandwidthAllocatorInterface::FOnBandwidthAllocatorInitializeSignup OnAllocatorSignup;

	UE::BandwidthAllocatorInterface::FOnBandwidthAllocatorCallbackSignup OnServiceCallbackSignup;

	UE::BandwidthAllocatorInterface::FOnBandwidthAllocatorStateChange OnAllocatorStateChange;

	UE::BandwidthAllocatorInterface::FOnServiceActiveStateUpdate OnServiceActiveStateUpdate;

	UE::BandwidthAllocatorInterface::FOnServiceBandwidthThrottleChange OnServiceBandwidthThrottleLimitChange;

	UE::BandwidthAllocatorInterface::FOnServiceGuaranteedBandwidthChange OnServiceGuaranteedBandwidthChange;

	UE::BandwidthAllocatorInterface::FOnServiceGameplayPriorityChange OnServiceGameplayPriorityChange;

	UE::BandwidthAllocatorInterface::FOnServiceIdlePriorityChange OnServiceIdlePriorityChange;

	UE::BandwidthAllocatorInterface::FOnBandwidthAllocatorDeregistration OnServiceDeregistration;

	UE::BandwidthAllocatorInterface::FOnBandwidthAllocatorIsReady OnAllocatorReadyCheck;

	UE::BandwidthAllocatorInterface::FOnRequestLastBandwidthMeasurementTime OnRequestLastBandwidthMeasurementTime;

	TSharedPtr<UE::BandwidthAllocatorInterface::FOnCheckServiceRegistration> OnCheckServiceRegistration;

	TSharedPtr<UE::BandwidthAllocatorInterface::FOnReportServiceBandwidthUtilization> OnServiceReportsBandwidthUtilization;

	std::atomic<bool> bBandwidthAllocatorIsReady = false;

	mutable FTransactionallySafeCriticalSection DelegateLock;

	friend class UDownlinkBandwidthServiceConfig;
	friend class UDownlinkBandwidthAllocatorSubsystem;
	friend class FDownlinkBandwidthAllocatorModule;
};

#undef UE_API