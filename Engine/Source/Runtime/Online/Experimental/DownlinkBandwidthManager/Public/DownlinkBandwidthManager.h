// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Containers/Ticker.h"

#define UE_API DOWNLINKBANDWIDTHMANAGER_API
#define UE_INVALID_BANDWIDTH_SERVICE_HANDLE -1

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthManager, Log, All);

// Useage for this callback will receive a parameter in Kbps
using FOnBandwidthUpdate = TUniqueFunction<void(int32&&)>;

namespace UE::BandwidthManager
{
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

	typedef int32 FServiceHandleID;

	struct FManagedServiceConfigurableData
	{
		FManagedServiceConfigurableData()
			: ComparisonValue(nullptr),
			InGameplayPriority(EBandwidthPriority::WhenAvailable),
			IdleGameplayPriority(EBandwidthPriority::WhenAvailable) {
		};

		FManagedServiceConfigurableData(const FManagedServiceConfigurableData& Copyable)
			: ComparisonValue(Copyable.ComparisonValue),
			InGameplayPriority(Copyable.InGameplayPriority),
			IdleGameplayPriority(Copyable.IdleGameplayPriority) {
		};

		// Shared Pointer for a preferred bandwidth cap, distribution will 
		// prefer the minimum between this and the calculated bandwidth.
		TSharedPtr<int32> ComparisonValue;
		// The priority to use when the client is considered in active gameplay
		EBandwidthPriority InGameplayPriority;
		// The priority to use when the client is considered in less active gameplay
		EBandwidthPriority IdleGameplayPriority;
	};

	struct FPriorityBucket
	{
		FPriorityBucket() {};
		int32 BandwidthAllocationForPriority = 0;
		uint8 NumberOfServicesAtPriority = 0;
	};
}

struct FManagedService
{

	FManagedService(FOnBandwidthUpdate&& CallBack)
		: bActiveConnection(false),
		ConfigData(),
		AllotedBandwidthKbps(0),
		OnBandwidthUpdate(MoveTemp(CallBack)) {
	};

	FManagedService(const FManagedService& Copyable)
		: bActiveConnection(Copyable.bActiveConnection), 
		ConfigData(Copyable.ConfigData),
		AllotedBandwidthKbps(Copyable.AllotedBandwidthKbps),
		OnBandwidthUpdate(MoveTemp(Copyable.OnBandwidthUpdate)) {};

	FString DebugName;
	bool bActiveConnection;
	UE::BandwidthManager::FManagedServiceConfigurableData ConfigData;
	int32 AllotedBandwidthKbps;
	// callback for subscriber to handle the new allotment that reports report back in Kbps
	FOnBandwidthUpdate&& OnBandwidthUpdate; 
};

class FDownlinkBandwidthManager
{

public:
	UE_NONCOPYABLE(FDownlinkBandwidthManager);

	FDownlinkBandwidthManager();
	~FDownlinkBandwidthManager();
	// --- Singleton access ---
	UE_API static FDownlinkBandwidthManager& Get();

	// --- CVar Enabled Check ---
	UE_API static bool IsEnabled();

	// --- Lifecycle (called by module) ---
	void Initialize();
	void Shutdown();

	// Service Initialization and registration with Distribution Manager, FOnBandwidthUpdate will report back in Kbps 
	UE_API UE::BandwidthManager::FServiceHandleID RegisterMonitoredService(
		const FString& ServiceName,
		UE::BandwidthManager::FManagedServiceConfigurableData& ServiceConfigData,
		bool StartActive = false,
		FOnBandwidthUpdate&& Callback = nullptr);

	// Removes service from manager considerations
	UE_API void UnregisterMonitoredService(const UE::BandwidthManager::FServiceHandleID& ServiceID);

	// Determines if service should be considered for distribution
	UE_API void SetActivationForService(const UE::BandwidthManager::FServiceHandleID& ServiceID, bool ActiveState);

	// Changes the associated Services Priority according to the priority state
	UE_API void ChangeServicePriority(const UE::BandwidthManager::FServiceHandleID& ServiceID, UE::BandwidthManager::EBandwidthPriority NewPriority, UE::BandwidthManager::EBandwidthDistributionPriorityState PriorityState);

	// Ways for the game to communicate back or check to see what priority distribution pattern the manager is in
	UE_API void SetDistributionGameplayState(UE::BandwidthManager::EBandwidthDistributionPriorityState State);
	UE::BandwidthManager::EBandwidthDistributionPriorityState GetDistributionGameplayState() const { return CurrentGameplayPriorityState; };

	// Sets the bandwidth Cap for the Manager to distribute across all services
	UE_API void SetIncomingBandwidthCap(int32 InKbps);

private:
	// Called once per frame/tick to apply an updated allotment based on active services
	void Tick();

	// Source of Bandwidth Assignment
	void DistributeBandwidth();

	// Called when services are altered to maintain PriorityBucketMapping
	void GeneratePriorityBucketMap();

	// Helper function to get priority based on CurrentGameplayPriority
	UE::BandwidthManager::EBandwidthPriority GetPriorityValueForService(const FManagedService& MonitoredService) const;

	// Allows for logging output of FDownlinkBandwidthManager, enabled via CVarDLBWEnableBandwidthLogging
	void Log();

	// Singleton instance pointer
	static TUniquePtr<FDownlinkBandwidthManager> Instance;

	mutable FTransactionallySafeCriticalSection Mutex;

	// Handle for the polling tick
	FTSTicker::FDelegateHandle TickHandle;

	// The hard cap used for determining bandwidth distribution
	int32 CapKbps = 0;

	// Incrementing Handle value for external services to track their FManagedService data within the manager
	int32 NextServiceId = UE_INVALID_BANDWIDTH_SERVICE_HANDLE;

	// Service Data Mapping
	TMap<UE::BandwidthManager::FServiceHandleID, FManagedService> TrackedServices;

	// Mapping of expected priorities to their calculated allotment of bandwidth
	TMap<UE::BandwidthManager::EBandwidthPriority, UE::BandwidthManager::FPriorityBucket> PriorityBucketMapping;

	// The Managers perceived state of gameplay to consider for distribution
	UE::BandwidthManager::EBandwidthDistributionPriorityState CurrentGameplayPriorityState = UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay;
};

#undef UE_API
