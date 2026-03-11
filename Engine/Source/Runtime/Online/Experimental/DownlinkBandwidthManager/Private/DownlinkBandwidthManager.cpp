// Copyright Epic Games, Inc. All Rights Reserved.

#include "DownlinkBandwidthManager.h"
#include "HAL/IConsoleManager.h"
#include "Math/NumericLimits.h"
//#include "Misc/ConfigCacheIni.h"

DEFINE_LOG_CATEGORY(LogDownlinkBandwidthManager);

namespace DLBW
{
	/// Console Variables to determine Manager behavior
	int32 GDefaultBandwidthToAllocate = 300000; // 300 Mbps
	static FAutoConsoleVariableRef CVarDLBWDefaultBandwidthToAllocate(
		TEXT("net.DLBW.DefaultBandwidth"),
		GDefaultBandwidthToAllocate,
		TEXT("Default value to use for bandwidth cap distribution in Kbps. Example: Average american home internet is 200-300Mbps, so we would use 200,000 - 300,000 for this value."),
		ECVF_Default);

	int32 GMinRequiredBandwidthDuringGameplay = 50000; // 50 Mbps
	static FAutoConsoleVariableRef CVarDLBWMinRequiredBandwidthDuringGameplay(
		TEXT("net.DLBW.MinGameplayBandwidth"),
		GMinRequiredBandwidthDuringGameplay,
		TEXT("Default value to use for bandwidth cap distribution in Kbps. Example: Average american home internet is 200-300Mbps, so we would use 200,000 - 300,000 for this value."),
		ECVF_Default);

	static TAutoConsoleVariable<int32> CVarDLBWPriorityWeightExponent(
		TEXT("net.DLBW.PriorityWeightExponent"),
		3,
		TEXT("Bias weight used as an exponent for bucket distribution."),
		ECVF_Default);

	static TAutoConsoleVariable<float> CVarDLBWDistributionPolling(
		TEXT("net.DLBW.DistributionPolling"),
		1.0f,
		TEXT("Dealy Time, per frame cycle to poll for changes needed in distribution."),
		ECVF_Default);

	static bool GEnableBandwidthLogging = false;
	static FAutoConsoleVariableRef CVarDLBWEnableBandwidthLogging(
		TEXT("net.DLBW.EnableLogging"),
		GEnableBandwidthLogging,
		TEXT("Turns on Logging for the manager, and will write out based on CVarDLBWDistributionPolling rate."),
		ECVF_Default);
}

/// Non-Member Functions
FString LexToString(UE::BandwidthManager::EBandwidthPriority Value)
{
	switch (Value)
	{
	case UE::BandwidthManager::EBandwidthPriority::HighPriority:
		return TEXT("High Priority");
	case UE::BandwidthManager::EBandwidthPriority::MediumPriority:
		return TEXT("Medium Prority");
	case UE::BandwidthManager::EBandwidthPriority::LowPriority:
		return TEXT("Low Priority");
	default:
		return TEXT("When Available");
	}
}

// ---------------------------
// Singleton backing pointer
// ---------------------------
TUniquePtr<FDownlinkBandwidthManager> FDownlinkBandwidthManager::Instance = nullptr;

/// Static Functions
FDownlinkBandwidthManager& FDownlinkBandwidthManager::Get()
{
	if (!Instance)
	{
		Instance = MakeUnique<FDownlinkBandwidthManager>();
	}
	check(Instance);
	return *Instance.Get();
}

/// Member Functions
FDownlinkBandwidthManager::FDownlinkBandwidthManager()
{

}

FDownlinkBandwidthManager::~FDownlinkBandwidthManager()
{
	TrackedServices.Empty();
}

void FDownlinkBandwidthManager::Initialize()
{
	SetIncomingBandwidthCap(DLBW::GDefaultBandwidthToAllocate);
	
	// return true for reschedule
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float InDeltaSeconds)->bool
		{
			// let's us evaulate distribution on time cycle needs should anything change
			Tick();
			return true;
		}), DLBW::CVarDLBWDistributionPolling.GetValueOnAnyThread());
}

void FDownlinkBandwidthManager::Shutdown()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	PriorityBucketMapping.Empty();
}

void FDownlinkBandwidthManager::SetIncomingBandwidthCap(int32 InKbps)
{
	UE::TScopeLock Lock(Mutex);

	if (CapKbps != InKbps)
	{
		CapKbps = InKbps;

		// a change to the cap value means we need to perform a full re-distribution
		GeneratePriorityBucketMap();
	}
}

UE::BandwidthManager::FServiceHandleID FDownlinkBandwidthManager::RegisterMonitoredService(
	const FString& ServiceName,
	UE::BandwidthManager::FManagedServiceConfigurableData& ServiceConfigData,
	bool StartActive /* = false*/,
	FOnBandwidthUpdate&& Callback /* = nullptr*/)
{
	UE::TScopeLock Lock(Mutex);

	FManagedService NewService(MoveTemp(Callback));
	NewService.DebugName = ServiceName;
	NewService.ConfigData = ServiceConfigData;
	NewService.bActiveConnection = StartActive;

	NextServiceId++;
	TrackedServices.Emplace(NextServiceId, NewService);

	TrackedServices.ValueSort([&](const FManagedService& ServiceA, const FManagedService& ServiceB) 
		{
			uint8 ValueA = (CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay) ? ServiceA.ConfigData.IdleGameplayPriority : ServiceA.ConfigData.InGameplayPriority;
			uint8 ValueB = (CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay) ? ServiceB.ConfigData.IdleGameplayPriority : ServiceB.ConfigData.InGameplayPriority;
			// Sorts in ascending priority, so lower numerical (higher listed) services can be alloted to first
			return ValueA > ValueB;
		});

	if (StartActive)
	{
		GeneratePriorityBucketMap();
	}

	return NextServiceId;
}


void FDownlinkBandwidthManager::UnregisterMonitoredService(UE::BandwidthManager::FServiceHandleID& ServiceID)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
	{
		return;
	}

	// Only regenerate if we actually remove a service
	if (TrackedServices.Remove(ServiceID) != 0)
	{
		ServiceID = UE_INVALID_BANDWIDTH_SERVICE_HANDLE;
		GeneratePriorityBucketMap();
	}
}

void FDownlinkBandwidthManager::SetActivationForService(const UE::BandwidthManager::FServiceHandleID& ServiceID, bool ActiveState)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		if (Service->bActiveConnection != ActiveState)
		{
			Service->bActiveConnection = ActiveState;
			GeneratePriorityBucketMap();
		}
	}
}

void FDownlinkBandwidthManager::ChangeServicePriority(const UE::BandwidthManager::FServiceHandleID& ServiceID, UE::BandwidthManager::EBandwidthPriority NewPriority, UE::BandwidthManager::EBandwidthDistributionPriorityState PriorityState)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		bool DidPriorityChange = false;
		switch (PriorityState) 
		{
		case UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay:
			DidPriorityChange = Service->ConfigData.IdleGameplayPriority != NewPriority;
			Service->ConfigData.IdleGameplayPriority = NewPriority;
			break;
		case UE::BandwidthManager::EBandwidthDistributionPriorityState::InGameplay:
			DidPriorityChange = Service->ConfigData.InGameplayPriority != NewPriority;
			Service->ConfigData.InGameplayPriority = NewPriority;
			break;
		default:
			DidPriorityChange = Service->ConfigData.InGameplayPriority != NewPriority
				|| Service->ConfigData.IdleGameplayPriority != NewPriority;
			Service->ConfigData.IdleGameplayPriority = NewPriority;
			Service->ConfigData.InGameplayPriority = NewPriority;
			break;
		}

		if (DidPriorityChange)
		{
			GeneratePriorityBucketMap();
		}
	}
}

int32 FDownlinkBandwidthManager::GetCurrentMaxAvailableBandwidthInBytes()
{
	int32 AvailableBandwithKbps = FMath::Abs(CapKbps);

	if (CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::InGameplay)
	{
		int32 ReducedBandwidth = CapKbps - ReservedGameplayBandwidthKbps;
		AvailableBandwithKbps = (ReducedBandwidth <= 0) ? DLBW::GMinRequiredBandwidthDuringGameplay : ReducedBandwidth;
	}

	//overflow protection for byte conversion
	constexpr int32 IntMax = TNumericLimits<int32>::Max(); 
	return (AvailableBandwithKbps > IntMax / UE::BandwidthManager::KilobitsToBytesConversionValue) ? IntMax : AvailableBandwithKbps * UE::BandwidthManager::KilobitsToBytesConversionValue;
}

void FDownlinkBandwidthManager::SetDistributionGameplayState(UE::BandwidthManager::EBandwidthDistributionPriorityState State)
{
	UE::TScopeLock Lock(Mutex);

	if (CurrentGameplayPriorityState != State)
	{
		CurrentGameplayPriorityState = State;
		GeneratePriorityBucketMap();
	}
}

void FDownlinkBandwidthManager::Tick()
{
	if (CapKbps != DLBW::GDefaultBandwidthToAllocate)
	{
		// Updates if Cvar is changed, and will handle DistributeBandwidth
		SetIncomingBandwidthCap(DLBW::GDefaultBandwidthToAllocate);
	}
	else
	{
		// Called as a background poll to see if redistribution is needed
		DistributeBandwidth();
	}

	if (DLBW::GEnableBandwidthLogging)
	{
		Log();
	}
}

void FDownlinkBandwidthManager::GeneratePriorityBucketMap()
{
	UE::TScopeLock Lock(Mutex);

	int32 BandwidthBudgetBytes = GetCurrentMaxAvailableBandwidthInBytes();
	if (BandwidthBudgetBytes <= 0)
	{
		UE_LOG(LogDownlinkBandwidthManager, Warning, TEXT("%s - BandwidthBudgetPerFrame was set to less than 0. Value: %i, CapKbps: %i"),
			ANSI_TO_TCHAR(__FUNCTION__), BandwidthBudgetBytes, CapKbps);
		return;
	}

	// If we are generating a new set of buckets, then we need to remove stale data
	if (PriorityBucketMapping.Num() != 0)
	{
		PriorityBucketMapping.Reset();
	}

	// We need to generate the current priority buckets since services could have changed
	for (TPair<UE::BandwidthManager::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		const FManagedService& ServiceRef = ServicePair.Value;
		if (!ServiceRef.bActiveConnection)
		{
			//if not active, then don't distribute bandwidth for it
			continue;
		}

		UE::BandwidthManager::FPriorityBucket& PriorityBucket = PriorityBucketMapping.FindOrAdd(GetPriorityValueForService(ServiceRef));
		PriorityBucket.NumberOfServicesAtPriority++;
	}
	
	// we do not need an exponent larger than 255, so this lets us make sure that value is not too large and within the limits of the formula
	uint8 WeightBiasExponent = FMath::Max<uint8>(1, static_cast<uint8>(DLBW::CVarDLBWPriorityWeightExponent.GetValueOnAnyThread()));
	const int32 BucketCount = PriorityBucketMapping.Num();
	int32 BucketNumber = 0;
	double OverallReduction = 0.0;
	for (TPair<UE::BandwidthManager::EBandwidthPriority, UE::BandwidthManager::FPriorityBucket>& PriorityPair : PriorityBucketMapping)
	{
		if (BandwidthBudgetBytes <= 0)
		{
			// we seem to be out of bandwidth
			break;
		}

		UE::BandwidthManager::FPriorityBucket& BucketRef = PriorityPair.Value;
		// This method of distribution allows the highest priority bucket to take the 
		// highest percentage based on a weighted exponent value, then trickle down the
		// remainder while still considering the weight.
		// Example:
		// PriorityList = [High, Medium, Low], WeightBiasExponent = 3
		// This would yield a starting WeightedPercentage = 0.702
		// The next Cycle would be interpolate from 0 - 0.702 and then WeightedPercentage = 0.209
		// The Overal Reduction becomes 0.911, meaning the final bucket gets 1-0.911 or 0.089
		// In Percentages of the total bandwidth that is 70.2, 20.9, and 8.9%
		// This is the total bandwidth each bucket is allowed and that bucket then needs to
		// subdivide its allowance across it's own services

		if (++BucketNumber == BucketCount)
		{
			// Last Item, we want to give out what's left to maximize bandwidth useage
			BucketRef.BandwidthAllocationForPriority = BandwidthBudgetBytes;
		}
		else
		{
			double WeightedPercentage = FMath::InterpEaseOut<double>(0.0, 1.0 - OverallReduction, 1.0f / (float)BucketCount, WeightBiasExponent);
			OverallReduction += WeightedPercentage;

			// This is why we are tracking the remainder by bandwidth and not used percentage
			int32 WeightedBandwidth = static_cast<int32>(static_cast<double>(BandwidthBudgetBytes) * WeightedPercentage);
			BandwidthBudgetBytes -= FMath::Min<int32>(WeightedBandwidth, BandwidthBudgetBytes);
			// ^^^ Prevents any potential negative roll over
			BucketRef.BandwidthAllocationForPriority = WeightedBandwidth;

		}
	}

	// Now that the buckets have been created/changed, we need to distribute bandwidth to services
	DistributeBandwidth();
}

void FDownlinkBandwidthManager::DistributeBandwidth()
{
	UE::TScopeLock Lock(Mutex);

	int32 BandwidthBudgetBytes = GetCurrentMaxAvailableBandwidthInBytes();
	if (BandwidthBudgetBytes <= 0)
	{
		UE_LOG(LogDownlinkBandwidthManager, Warning, TEXT("%s - BandwidthBudgetPerFrame was set to less than 0. Value: %i, CapKbps: %i"), 
			ANSI_TO_TCHAR(__FUNCTION__), BandwidthBudgetBytes, CapKbps);
		return;
	}

	// Distributes Allocations based on bucket allowance
	for (TPair<UE::BandwidthManager::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		if (BandwidthBudgetBytes <= 0)
		{
			// we seem to be out of bandwidth
			break;
		}

		FManagedService& ServiceRef = ServicePair.Value;
		if (!ServiceRef.bActiveConnection)
		{
			//if not active, then don't distribute bandwidth for it
			ServiceRef.AllotedBandwidthKbps = 0;
			if (ServiceRef.OnBandwidthUpdate.IsSet() && ServiceRef.AllotedBandwidthKbps > 0)
			{
				ServiceRef.OnBandwidthUpdate(MoveTemp(ServiceRef.AllotedBandwidthKbps));
			}
			continue;
		}

		if (UE::BandwidthManager::FPriorityBucket* PriorityBucket = PriorityBucketMapping.Find(GetPriorityValueForService(ServiceRef)))
		{
			// Gives us the highest available bandwidth this priority can have based on total service needs
			int32 CurrentServiceAbsoluteBandwidth = PriorityBucket->BandwidthAllocationForPriority / PriorityBucket->NumberOfServicesAtPriority;

			// If reducing BandwidthBudgetBytes by CurrentServiceAbsoluteBandwidth would yield less than 0 (rollover) then use the smallest
			int32 BandwidthToUse = FMath::Min(BandwidthBudgetBytes,CurrentServiceAbsoluteBandwidth) / UE::BandwidthManager::KilobitsToBytesConversionValue; //bytes to Kb
			if (ServiceRef.ConfigData.ComparisonValue.IsValid())
			{
				// Then take the minimum bandwidth between the "need" and available
				int32 ComparisonBandwidth = FMath::Max(0, *ServiceRef.ConfigData.ComparisonValue.Get());
				ServiceRef.AllotedBandwidthKbps = FMath::Min(BandwidthToUse, ComparisonBandwidth);
			}
			else
			{
				ServiceRef.AllotedBandwidthKbps = BandwidthToUse;
			}

			// reduce total amount by amount distributed
			BandwidthBudgetBytes -= ServiceRef.AllotedBandwidthKbps * UE::BandwidthManager::KilobitsToBytesConversionValue;

			if (ServiceRef.OnBandwidthUpdate.IsSet() && ServiceRef.AllotedBandwidthKbps > 0)
			{
				ServiceRef.OnBandwidthUpdate(MoveTemp(ServiceRef.AllotedBandwidthKbps));
			}
		}
	}
}

UE::BandwidthManager::EBandwidthPriority FDownlinkBandwidthManager::GetPriorityValueForService(const FManagedService& MonitoredService) const
{
	return (CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay) ? MonitoredService.ConfigData.IdleGameplayPriority : MonitoredService.ConfigData.InGameplayPriority;
}

void FDownlinkBandwidthManager::Log()
{
	UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("FDownlinkBandwidthManager Logging Breakdown:\n"));

	UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("FDownlinkBandwidthManager Internal Data:"));
	UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Default Bandwidth Cap in Kbps: %i"), static_cast<int>(DLBW::GDefaultBandwidthToAllocate));
	UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Minimum Bandwidth Cap during gameplay in Kbps: %i"), static_cast<int>(DLBW::GMinRequiredBandwidthDuringGameplay));
	UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Current Bandwidth Cap in Kbps: %i"), static_cast<int>(CapKbps));
	UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Current Gameplay Priority State: %s"), 
		(CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay) ? TEXT("Outside Normal Gameplay") : TEXT("In Active Gameplay"));
	UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Tick Polling in seconds: %0.3f"), DLBW::CVarDLBWDistributionPolling.GetValueOnAnyThread());

	UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("FDownlinkBandwidthManager Prioritization:"));
	UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Priority Weight Exponent: %i"), static_cast<int>(DLBW::CVarDLBWPriorityWeightExponent.GetValueOnAnyThread()));

	for (TPair<UE::BandwidthManager::EBandwidthPriority, UE::BandwidthManager::FPriorityBucket>& BucketData : PriorityBucketMapping)
	{
		UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Bucket Priority Value: %s"), *LexToString(BucketData.Key));
		UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Bucket Service Count: %u"), static_cast<unsigned int>(BucketData.Value.NumberOfServicesAtPriority));
		UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Bandwidth for this Bucket: %i"), static_cast<int>(BucketData.Value.BandwidthAllocationForPriority));
	}

	UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("FDownlinkBandwidthManager Tracked Services:"));
	for (TPair<UE::BandwidthManager::FServiceHandleID, FManagedService>& ServiceData : TrackedServices)
	{
		UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Tracked Service ID: %i, Name: %s"), static_cast<int>(ServiceData.Key), *ServiceData.Value.DebugName);
		UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Service Gameplay Priority Value: %s"), *LexToString(ServiceData.Value.ConfigData.InGameplayPriority));
		UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Service Gameplay Priority Value: %s"), *LexToString(ServiceData.Value.ConfigData.IdleGameplayPriority));
		UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Is Service Currently Active: %s"), (ServiceData.Value.bActiveConnection) ? TEXT("True") : TEXT("False"));
		if (!ServiceData.Value.ConfigData.ComparisonValue.IsValid())
		{
			UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Service Comparision Value: Null"));
		}
		else
		{
			UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Service Comparision Value: %i"), static_cast<int>(*ServiceData.Value.ConfigData.ComparisonValue.Get()));
		}

		UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Service Alloted Bandwidth in Kbps: %i"), static_cast<int>(ServiceData.Value.AllotedBandwidthKbps));
		UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("Service Bound Callback: %s\n"), (ServiceData.Value.OnBandwidthUpdate.IsSet()) ? TEXT("Set") : TEXT("Unset"));
	}

	UE_LOG(LogDownlinkBandwidthManager, Log, TEXT("FDownlinkBandwidthManager Logging Complete."));
}