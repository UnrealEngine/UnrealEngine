// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "HAL/CriticalSection.h"
#include "Logging/LogMacros.h"
#include "Misc/Optional.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "Subsystems/EngineSubsystem.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "DownlinkBandwidthAllocatorInterface.h"

#include <atomic>

#include "DownlinkBandwidthAllocatorSubsystem.generated.h"

#define UE_API DOWNLINKBANDWIDTHALLOCATOR_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthAllocator, Log, All);
UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthAllocatorReactiveGameplay, Log, All);

class IBandwidthMeasurementToolFeature;
class UGameInstance;
struct FBandwidthAllocatorConfigPreset;

namespace UE::DownlinkBandwidthAllocator::Tests
{
	struct FBandwidthAllocatorTestFixture;
	struct FDownlinkBandwidthAllocatorTestAccessor;
}

namespace UE::BandwidthAllocatorInterface
{
	enum EReactiveGameplayProtectionProbeStateDirection : uint8
	{
		DecreasingBandwidth = 0,
		HoldingBandwidth = 1,
		IncreasingBandwidth = 2
	};

	enum ENetworkQualityDifference : uint8
	{
		QualityIsWorse = 0,
		QualityIsEqual = 1,
		QualityIsBetter = 2
	};

	typedef int32 FServiceHandleID;

	constexpr FServiceHandleID InvalidServiceHandle = -1;

	DECLARE_MULTICAST_DELEGATE(FOnCVarSetSubscription);

	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FOnAllocatorStateChange, EBandwidthDistributionPriorityState);

	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FOnAllocatorReady, const bool);

	struct FManagedServiceConfigurableData
	{
		FManagedServiceConfigurableData()
			: InGameplayPriority(EBandwidthPriority::WhenAvailable),
			IdleGameplayPriority(EBandwidthPriority::WhenAvailable) {
		};

		FManagedServiceConfigurableData(const FManagedServiceConfigurableData& Copyable)
			: BandwidthThrottleLimitInKbps(Copyable.BandwidthThrottleLimitInKbps),
			GuaranteedBandwidthInKbps(Copyable.GuaranteedBandwidthInKbps),
			InGameplayPriority(Copyable.InGameplayPriority),
			IdleGameplayPriority(Copyable.IdleGameplayPriority) {
		};

		// The allocator will prefer the minimum between this and the distributed bandwidth,
		// and is intended for usage with items such as write protection.
		int32 BandwidthThrottleLimitInKbps = 0;
		// This will be preferred over the distributed bandwidth, if the distribution
		// is too low and if the bandwidth is available. Can lead to starvation.
		int32 GuaranteedBandwidthInKbps = 0;
		// The priority to use when the client is considered in active gameplay
		EBandwidthPriority InGameplayPriority;
		// The priority to use when the client is considered in less active gameplay
		EBandwidthPriority IdleGameplayPriority;
	};

	// Structure that is a collection of networking performance data to score and determine if additional gameplay padding is needed
	struct FGameplayBandwidthProtectionScoring
	{
		float PacketLossProportion = 0.0f;
		float BaselinePingMS = 0.0f;
		float AveragePingVarianceMS = 0.0f;
		float LocalExactPing = 0.0f;
	};

	struct FReactiveBandwidthWindowMeasurement
	{
		double StartTimestamp = 0.0;
		float AvgPing = 0.0f;
		float AvgPingDiff = 0.0f;
		float BaselinePing = 0.0f;
		float AvgPacketLoss = 0.0f;
		float AvgPacketLossDiff = 0.0f;
		float AvgBandwidthUsageKbps = 0.0f;
		int32 SampleCount = 0;
		int32 TargetBandwidthRating = -1;
		int32 ActualBandwidthRating = -1;
	};

	struct FPriorityBucket
	{
		FPriorityBucket() {};

		TArray<FServiceHandleID> ServicesForThisPriorityBucket;
		int32 BandwidthAllocatedForPriorityBucketBytes = 0; // Counted up as the bandwidth is allocated
	};

	// Bandwidth reserved during gameplay before any configuration is applied
	constexpr int32 DefaultReservedGameplayBandwidthKbps = 10000;

	// Floor for the gameplay reserve before any configuration is applied
	constexpr int32 DefaultMinReservedGameplayBandwidthKbps = 500;

	// Returns the enumerator name, such as "HighPriority". Config presets use the same names for service priorities.
	UE_API FString LexToString(EBandwidthPriority Value);

	// Returns "Decreasing", "Holding" or "Increasing"
	UE_API FString LexToString(EReactiveGameplayProtectionProbeStateDirection Value);
}

// The single list of config fields as Field(Type, Name).
// Expanded to declare FBandwidthAllocatorDynamicConfig and FBandwidthAllocatorDefinedConfig, and wherever code needs every field by name, such as applying overrides and importing ini presets.
#define UE_DLBW_CONFIG_FIELDS(Field) \
	Field(bool, EnableEnforceBandwidth) \
	Field(float, BandwidthProportionToUse) \
	Field(float, BandwidthProportionToUseNonGameplay) \
	Field(int32, RolloutPercentage) \
	Field(float, PriorityWeightFactor) \
	Field(bool, EnableAdditionalGameplayProtection) \
	Field(float, GameplayQualityPaddingLossLower) \
	Field(float, GameplayQualityPaddingLossUpper) \
	Field(float, GameplayQualityPaddingLatencyLower) \
	Field(float, GameplayQualityPaddingLatencyUpper) \
	Field(float, GameplayQualityPaddingLatencyShiftMS) \
	Field(float, GameplayQualityScoringDelta) \
	Field(float, GameplayProtectionRecoveryTimeInSeconds) \
	Field(float, GameplayQualityPaddingStepExp) \
	Field(bool, EnableReactiveGameplayProtection) \
	Field(int32, ReactiveGameplayWindowCount) \
	Field(float, ReactiveGameplayWindowTimeSeconds) \
	Field(int32, ReactiveGameplayNumRatingSegments) \
	Field(int32, ReactiveGameplayLowestRatingSegmentKbps) \
	Field(float, ReactiveGameplayThresholdRatingExponent) \
	Field(float, ReactiveGameplayPingDiffMinimumMs) \
	Field(float, ReactiveGameplayPingDiffProportion) \
	Field(float, ReactiveGameplayPacketLossThreshold)

// Optional config driven by game code or an ini preset. Only the fields that are set override the DefinedConfig.
struct FBandwidthAllocatorDynamicConfig
{
#define UE_DLBW_DECLARE_OPTIONAL_CONFIG_FIELD(Type, Name) TOptional<Type> Name{};
	UE_DLBW_CONFIG_FIELDS(UE_DLBW_DECLARE_OPTIONAL_CONFIG_FIELD)
#undef UE_DLBW_DECLARE_OPTIONAL_CONFIG_FIELD
};

// The "source of truth" config the BandwidthAllocator reads from. Other overrides modify this config.
struct FBandwidthAllocatorDefinedConfig
{
#define UE_DLBW_DECLARE_CONFIG_FIELD(Type, Name) Type Name{};
	UE_DLBW_CONFIG_FIELDS(UE_DLBW_DECLARE_CONFIG_FIELD)
#undef UE_DLBW_DECLARE_CONFIG_FIELD
};

struct FManagedService
{

	FManagedService(UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&& CallBack)
		: bActiveConnection(false),
		ConfigData(),
		AllotedBandwidthKbps(0),
		BandwidthUtilizedByServiceKbps(0),
		OnBandwidthUpdate(MoveTemp(CallBack)) {
	};

	FString ServiceName;
	bool bActiveConnection;
	UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData ConfigData;
	int32 AllotedBandwidthKbps;
	int32 BandwidthUtilizedByServiceKbps;
	/** Callback for subscriber to handle the new allotment, reported back in Kbps. Owned by value so the TFunction's captured state remains valid for the lifetime of this service entry. */
	UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback OnBandwidthUpdate;
};

// Used to track the allocated and used bandwidth for each service for telemetry purposes
struct FBandwidthServiceAverageUsage
{
	FString ServiceName;
	int32 SampleCount = 0;
	int32 AllocatedBandwidthKbpsSum = 0;
	int32 BandwidthUtilizationKbpsSum = 0;
};

// Telemetry snapshot for analytics reporting
struct FBandwidthAllocatorTelemetry
{
	bool bEnforcing = false;
	int32 MeasuredBandwidthKbps = 0;
	float MeasurementDurationSec = 0.f;
	int32 MeasurementRequestCount = 0;
	int32 MeasurementCompletedCount = 0;
	int32 MeasurementHistoryCount = 0;
	int32 MeasurementAverageKbps = 0;
	int32 EffectiveBandwidthKbps = 0;
	float BandwidthPercentage = 0.f;
	int32 RolloutPercentage = 0;
	int32 MinGameplayReserveKbps = 0;
	int32 NumRegisteredSystems = 0;
	int32 DecisionCount = 0;
	int32 ReallocationCount = 0;
	int32 AllocatorErrors = 0;
	bool bInGameplay = false;

	// Gameplay Protection Metrics
	bool bIsGameplayProtectionEnabled = false;
	float PacketLossSoftPercentage = 0.0f;
	float PacketLossHardPercentage = 0.0f;
	float PingVarianceSoftPercentage = 0.0f;
	float PingVarianceHardPercentage = 0.0f;
	float AverageGameplayNetworkingScorePercentage = 0.0f;
	float AverageGameplayNetworkingScoreDeltaPercentage = 0.0f;
	float GameplayNetworkingScoreDeltaPercentage = 0.0f;
	int32 AdditionalGameplayBandwidthPaddingKbps = 0;
	float PercentageTimeActivePadding = 0.0f;

	// Reactive Gameplay Protection Metrics, averaged over the reactive windows completed during gameplay
	bool bIsReactiveGameplayProtectionEnabled = false;
	int32 ReactiveWindowCount = 0;
	float ReactiveAverageTargetCapPercentage = 0.0f;
	int32 ReactiveAverageTargetBandwidthKbps = 0;
	float ReactivePercentageTimeAtMaxRating = 0.0f;
	float ReactivePercentageTimeAtMinRating = 0.0f;
	int32 ReactiveMostCommonRating = -1;
	// Current window minus best window, only counted for windows whose bandwidth usage exceeded 10% of the target bandwidth
	float ReactiveAveragePingDiffMs = 0.0f;
	// Windows whose bandwidth usage was at most 10% of the target bandwidth
	int32 ReactiveLowUsageWindowCount = 0;
	float ReactiveAveragePingLowUsageMs = 0.0f;
	// Windows where network quality was worse and the decision stepped the rating down, including windows already at the lowest rating
	int32 ReactiveWorseQualityWindowCount = 0;
	float ReactiveAveragePingWorseQualityMs = 0.0f;
	// Worse quality average minus low usage average, so a positive value means ping was lower under low bandwidth usage. Only set when both counts are non-zero.
	float ReactivePingImprovementUnderLowBandwidthMs = 0.0f;

	// Measurement quality
	bool bMeasurementSuccess = false;
	FString MeasurementResult = TEXT("NotAttempted"); // "Success", "Failed", "NotAttempted"
	float MeasurementVariancePercent = 0.f;
	int32 MeasurementMinKbps = 0;
	int32 MeasurementMaxKbps = 0;

	// Service tracking
	TMap<UE::BandwidthAllocatorInterface::FServiceHandleID, FBandwidthServiceAverageUsage> AverageUsagePerService;
};

struct FBandwidthServiceSnapshot
{
	int32 ServiceID = UE::BandwidthAllocatorInterface::InvalidServiceHandle;
	FString ServiceName;
	int32 AllotedBandwidthKbps = 0;
	int32 BandwidthUtilizationKbps = 0;
};

/**
 * UDownlinkBandwidthAllocatorSubsystem
 *
 * Divides the client's downlink bandwidth between registered services by priority, and protects gameplay traffic.
 * It exists for the length of application runtime, and registers itself as the IDownlinkBandwidthAllocatorInterface modular feature.
 * In the editor it is active only during PIE sessions, in a client for the whole process.
 */
UCLASS(MinimalAPI)
class UDownlinkBandwidthAllocatorSubsystem : public UEngineSubsystem, public IDownlinkBandwidthAllocatorInterface
{
	GENERATED_BODY()

public:
	// Returns the allocator for a client world, or nullptr for a dedicated server world, matching the old per-game-instance lookup
	UE_API static UDownlinkBandwidthAllocatorSubsystem* Get(const UWorld* World);

	template <typename DerivedClass>
	static DerivedClass* Get(const UWorld* World)
	{
		static_assert(std::is_base_of_v<UDownlinkBandwidthAllocatorSubsystem, DerivedClass>, "DerivedClass must derive from UDownlinkBandwidthAllocatorSubsystem");
		return Cast<DerivedClass>(Get(World));
	}

	//~ Begin USubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override final;
	UE_API virtual void Deinitialize() override final;
	//~ End USubsystem interface

	//~ Begin IDownlinkBandwidthAllocatorInterface
	UE_API virtual void InitiateAllocatorSignup(UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData&& ServiceData) override;
	UE_API virtual void SetServiceCallback(const FString& ServiceName, UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&& AllocationCallback) override;
	UE_API virtual void ChangeServiceActiveState(const FString& ServiceName, bool bEnableServiceAllocation) override;
	UE_API virtual void ChangeServiceBandwidthThrottleLimit(const FString& ServiceName, int32 NewThrottleLimitInKbps) override;
	UE_API virtual void ChangeServiceGuaranteedBandwidth(const FString& ServiceName, int32 NewGuaranteedBandwidthInKbps) override;
	UE_API virtual void ChangeServiceInGameplayPriority(const FString& ServiceName, UE::BandwidthAllocatorInterface::EBandwidthPriority NewInGameplayAllocationPriority) override;
	UE_API virtual void ChangeServiceIdleGameplayPriority(const FString& ServiceName, UE::BandwidthAllocatorInterface::EBandwidthPriority NewIdleGameplayAllocationPriority) override;
	UE_API virtual FDelegateHandle ListenToAllocatorStateChange(UE::BandwidthAllocatorInterface::FOnPriorityStateChange&& Callback) override;
	UE_API virtual void UnBindFromAllocatorStateChange(FDelegateHandle Handle) override;
	UE_API virtual void UnregisterFromBandwidthAllocator(const FString& ServiceName) override;
	UE_API virtual FDelegateHandle IsBandwidthAllocatorReady(TFunction<void(const bool)> Callback) override;
	UE_API virtual void UnBindFromAllocatorIsReady(FDelegateHandle Handle) override;
	UE_API virtual void ReportBandwidthUtilizationKbps(const FString& ServiceName, int32 BandwidthUsedKbps) override;
	UE_API virtual void TrackAllocatorErrors() override;
	UE_API virtual bool IsUsingGameplayPrioritization() const override;
	UE_API virtual bool IsEnforcingAllocations() const override;
	UE_API virtual bool IsServiceCurrentlyRegistered(const FString& ServiceName) const override;
	UE_API virtual double GetLastCompletedBandwidthMeasurementTimeSec() const override;
	//~ End IDownlinkBandwidthAllocatorInterface

	// Helper Function to allow subclasses the ability to manage Dynamic Config data
	UE_API void UpdateDynamicConfig(const FBandwidthAllocatorDynamicConfig& DynamicConfig, bool bAlsoUpdateDefinedConfig = false);

	// Check for whether or not client bandwidth is being measured
	UE_API bool IsBandwidthMeasurementInProgress() const;

	// Requests a new bandwidth measurement (no-ops if one is already in progress or the tool is disabled)
	UE_API void RequestBandwidthMeasurement();

	// Adds a scoring series to the protection scoring history to be averaged and compared against internal thresholds to apply additional gameplay bandwidth padding
	UE_API void RecordGameplayBandwidthProtectionScoring(const UE::BandwidthAllocatorInterface::FGameplayBandwidthProtectionScoring& NewGameplayBandwidthScoring);

	// Acts as the trigger point for allocation state transition
	UE_API void SetDistributionGameplayState(UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState State);

	// Returns a snapshot of telemetry state for analytics reporting
	UE_API FBandwidthAllocatorTelemetry GetTelemetrySnapshot() const;

	// Resets accumulated telemetry counters (called after analytics flush)
	UE_API void ResetTelemetryCounters();

	// Returns a snapshot of all tracked services for debug display
	UE_API TArray<FBandwidthServiceSnapshot> GetServiceSnapshots() const;

	/**
	 * Returns the allocator to the state a freshly constructed one holds, keeping the polling tick,
	 * the measurement tool binding and every registered delegate.
	 * Unregisters every registered service as well
	 */
	UE_API void ResetInternalState();

	// Returns the number of registered services (for telemetry A/B population flags)
	UE_API int32 GetNumRegisteredServices() const;

	// Core logic loop that checks for config changes, distributes bandwidth and updates telemetry tracking.
	// Public so UnitTests can drive a re-evaluation without waiting for the polling tick.
	UE_API void Tick();

	// Allows for logging output of the allocator, enabled via net.DLBW.PrintLog
	UE_API void LogAllocatorState(bool bPrint);

	// Pushes UDownlinkBandwidthAllocatorConfig values into the allocator. The DefinedConfig refreshes on the next Tick.
	void ApplyAllocatorConfig();

	// Call after UDownlinkBandwidthAllocatorConfig::ConfigPresets reloads. The DefinedConfig refreshes on the next Tick.
	UE_API static void MarkConfigPresetsChanged();

	// Signs up every service listed in UDownlinkBandwidthServiceConfig, and the net.BA.AddTestingIAXService entry
	void SignUpConfiguredServices();

protected:
	// Queries for the local player controller and sets the reserved gameplay bandwidth for BA
	void SetReservedGameplayBandwidthCap();

	// Runs once for each activation, after allocator initialization has completed.
	// In the editor that is once per PIE session, in a client it is once per process.
	virtual void OnAllocatorInitialized() {}

	// Runs once for each activation. In the editor that is once per PIE session, in a client it is once per process.
	virtual void OnAllocatorDeinitialized() {}

	// Response on game instance start for child classes
	virtual void OnClientGameInstanceStarted(UGameInstance* GameInstance) {}

private:
	// Handles the activation logic for the subsystem once PIE has initiated or a client has initialized
	void ActivateAllocator();

	// Handles the teardown logic meant to mirror the cases present for activation
	void DeactivateAllocator();

	// Wrapper to call OnClientGameInstanceStarted when the game instance is not a dedicated server
	void HandleGameInstanceStarted(UGameInstance* GameInstance);

	// Starts the polling tick, the measurement tool binding and the per-activation state
	void StartAllocation();

	// Stops the polling tick and the measurement tool listener
	void StopAllocation();

	// Called by the polling tick. Refreshes the gameplay reserve from the local player, then runs Tick.
	void PollAllocator();

	// On true, registers queued signups and delivers waiting callbacks, then notifies ready listeners. On false, notifies ready listeners.
	void SetInterfaceReady(bool bIsReady);

	// Registers a service or refreshes its config, and delivers any callback waiting for it. Expects Mutex to be held.
	void ApplyServiceSignup(UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData&& ServiceData);

	// Is the allocator configured to enforce bandwidth allocation? False means 'dark mode' and so allocations would not be applied
	bool IsEnforcementEnabled() const;

	const FBandwidthAllocatorDefinedConfig& GetDefinedConfig() const;

	// Check to see if the probability check for roll out has passed/failed
	bool HasLocalUserPassedRolloutCheck() const;

	// Check to see if the probability check for roll out has passed/failed and Enforcement is enabled
	bool HasValueEnforcementPassed() const;

	// Service Initialization and registration, the callback will report back in Kbps
	UE::BandwidthAllocatorInterface::FServiceHandleID RegisterMonitoredService(
		const FString& ServiceName,
		UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData& ServiceConfigData,
		bool StartActive = false,
		UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&& Callback = nullptr);

	// Removes service from allocator considerations and invalidates ServiceID after
	void UnregisterMonitoredService(UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID);

	// Applies a full config refresh (e.g. from hotfix) to an already registered service. Does not alter active state.
	void UpdateServiceConfig(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, const UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData& NewConfigData);

	// Updates a currently registered system's allocation callback
	void UpdateServiceAllocationCallback(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&& AllocationCallback);

	// Determines if service should be considered for distribution
	void SetActivationForService(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, bool ActiveState);

	// Updates Service's Configurable GuaranteedAvailableBandwidthInKbps
	void UpdateServiceGuaranteedAvailableBandwidth(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, int32 NewCap);

	// Updates Service's Configurable BandwidthThrottleLimitInKbps
	void UpdateServiceBandwidthThrottleLimit(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, int32 NewThrottle);

	// Changes the associated Services Priority according to the priority state
	void ChangeServicePriority(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, UE::BandwidthAllocatorInterface::EBandwidthPriority NewPriority, UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState PriorityState);

	// Updates Service's utilized bandwidth amount
	void UpdateServiceUtilizationBandwidth(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, int32 NewUtilizationAmountKbps);

	// Query to find the Service handle assigned, by service name
	UE::BandwidthAllocatorInterface::FServiceHandleID GetServiceHandleByName(const FString& ServiceName) const;

	// Sets the bandwidth Cap for the allocator to distribute across all services
	void SetIncomingBandwidthCap(int32 InKbps);

	// Sets the Gameplay bandwidth for the allocator to reserve during the gameplay state
	void SetGameplayBandwidthCap(int32 InKbps) { ReservedGameplayBandwidthKbps = InKbps; };

	// Sets the minimum Gameplay bandwidth for the allocator to reserve during the gameplay state
	void SetGameplayBandwidthCapMinimum(int32 InKbps) { MinReservedGameplayBandwidthKbps = InKbps; };

	// Increments TelemetryAllocatorErrors so the allocator can internally track overall correctness
	void TrackAllocationErrors() { TelemetryAllocatorErrors++; };

	// Returns the timestamp (FPlatformTime::Seconds) of the last completed measurement, or 0 if none
	double GetLastMeasurementTimeSec() const;

	// Binds for Subscription when CVar values get set/changed
	FDelegateHandle BindToCVarSubscription(TFunction<void()> CallBack);

	// Removes Delegate Callback for CVarSubscriptionDelegate
	void UnbindToCVarSubscription(FDelegateHandle& Handle);

	// Broadcasts CVarSubscriptionDelegate
	void BroadcastCVarSubscription();

	// Sets DefinedConfig to the values defined by CVars/Hotfixes
	void UpdateDefinedConfigFromCVars();

	// Caches this struct internally as the DynamicConfig, but doesn't update DefinedConfig
	void SetDynamicConfig(const FBandwidthAllocatorDynamicConfig& DynamicConfigStruct);

	// For each property in the DynamicConfig, if it's Set to a valid value, copy it over the one in DefinedConfig
	// This allows Game-code defined DynamicConfig to take precedence over the CVars (only if GEnableDynamicConfig is true)
	void UpdateDefinedConfigFromDynamicConfig();

	// Emits allocator state, per-tick deltas, and measurement data to the CSV profiler
	void UpdateCsvStats();

	// Writes bandwidth configuration to CSV metadata, emitting only the values that changed
	void UpdateCsvMetadata();

	// Sorts TrackedServices in ascending priority for the current gameplay priority state. Expects Mutex to be held.
	void SortTrackedServicesByPriority();

	// Sets CurrentBandwidthUsageKbps to the sum of the utilization each tracked service reported. Expects Mutex to be held.
	void RecalculateCurrentBandwidthUsage();

	// Source of Bandwidth Assignment
	void CalculatePriorityBucketsAndDistributeBandwidth();

	// Calculates the bandwidth limits for each Reactive Bucket
	void UpdateReactiveRatingThresholds();

	// Helper function to get priority based on CurrentGameplayPriority
	UE::BandwidthAllocatorInterface::EBandwidthPriority GetPriorityValueForService(const FManagedService& MonitoredService) const;

	// Helper function to get the current available bandwidth to distribute based on gameplay state
	int32 GetCurrentMaxAvailableBandwidthInBytes();

	// Helper to calculate Difference of Gameplay Protection Scoring, always returns a positive 0-1 difference
	float GetGameplayProtectionScoringDifference() const;

	// Determines the preferred degradation score metric to use for gameplay protection, value will be 0-1
	float CalculateGameplayDegradationScore() const;

	// Calculates the amount of gameplay protection padding to reserve from bandwidth
	void EvaluateGameplayNetworkingPerformance();

	// Adds one sample to the gameplay protection telemetry averages.
	void AccumulateGameplayProtectionTelemetry();

	// Adds a sample to the service usage telemetry for active services
	void AccumulateServiceUsageTelemetry();

	// Adds one completed reactive window to the reactive protection telemetry. bPingDiffEvaluated is false when the window skipped the network quality comparison.
	// bDecreasedForWorseQuality is true when the comparison found worse quality and the decision stepped the rating down.
	void AccumulateReactiveProtectionTelemetry(const UE::BandwidthAllocatorInterface::FReactiveBandwidthWindowMeasurement& CompletedWindow, bool bPingDiffEvaluated, bool bDecreasedForWorseQuality);

	// Zeroes the reactive protection telemetry. The caller must hold Mutex.
	void ResetReactiveTelemetryCounters();

	// Maps Packet loss to thresholds for scoring
	float ScorePacketLossAccordingToThresholds() const;

	// Maps Ping Variance to thresholds for scoring
	float ScoreLatencyAccordingToThresholds() const;

	// Returns the currently registered bandwidth measurement tool, or nullptr when none is registered
	IBandwidthMeasurementToolFeature* GetMeasurementToolFeature() const;

	// Binds for completed measurements as soon as a measurement tool registers itself
	void HandleModularFeatureRegistered(const FName& Type, IModularFeature* Feature);

	// Adds one ping and packet loss sample to the current reactive window, and completes the window once its time has passed. CurrentTime is in FPlatformTime::Seconds.
	void CalculateReactiveGameplayBandwidth(float CurrentPing, float CurrentPacketLoss, double CurrentTime);

	// Returns the reactive windows and probe state to how StartAllocation leaves them
	void ResetReactiveState();

	/**
	 * Clears the gameplay protection state, both adaptive and reactive.
	 * Keeps registered services, the cap, config, measurements, the current bandwidth usage, and telemetry.
	 */
	void ResetGameplayProtectionState();

	// Writes the Reactive Gameplay Protection ratings, windows, and probe direction to their own debug display category
	void LogReactiveGameplayProtection(bool bPrint);

	// Sends the services, priority buckets and budget from the most recent distribution to their own debug display category
	void PublishAllocationSnapshot();

	// For each property in Overrides that is set, copy it over the one in DefinedConfig
	void ApplyOverridesToDefinedConfig(const FBandwidthAllocatorDynamicConfig& Overrides);

	// Applies the UDownlinkBandwidthAllocatorConfig preset that net.DLBW.ConfigPreset selects on top of DefinedConfig
	void UpdateDefinedConfigFromConfigPreset();

	// Returns the UDownlinkBandwidthAllocatorConfig preset that net.DLBW.ConfigPreset names, or nullptr when the name is empty or matches no preset
	const FBandwidthAllocatorConfigPreset* FindSelectedConfigPreset() const;

	// Returns the connection cap override in effect: the selected preset's CapOverrideKbps if positive, otherwise net.DLBW.CapOverrideKbps. 0 means no override.
	int32 GetCapOverrideKbps() const;

	// Returns the proportion of available bandwidth to use for the current gameplay state, clamped to 0-1.
	// Outside gameplay this is BandwidthProportionToUseNonGameplay, unless that is negative, in which case it falls back to BandwidthProportionToUse.
	float GetActiveBandwidthProportion() const;

	// Returns the selected preset's DisableGameplayReserveBudget if set, otherwise net.DLBW.DisableGameplayReserveBudget
	bool IsGameplayReserveBudgetDisabled() const;

	// Returns the config the service registered with, with the selected preset's override for that service name applied on top
	UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData GetConfigurableDataFromServiceOrOverride(const FManagedService& Service) const;

	// Compare the CurrentWindow's Ping/PacketLoss stats against Best and determine if the network quality is better, worse or equal. Updates the Diff stats in CurrentWindow.
	UE::BandwidthAllocatorInterface::ENetworkQualityDifference CalculateNetworkQualityChange(UE::BandwidthAllocatorInterface::FReactiveBandwidthWindowMeasurement& CurrentWindow, float InBestAvgPing, float InBestAvgPacketLoss);

	mutable FTransactionallySafeCriticalSection Mutex;

	// Handle for the polling tick
	FTSTicker::FDelegateHandle TickHandle;

	// The hard cap used for determining bandwidth distribution
	int32 CapKbps = 0;

	// The budget the most recent DistributeBandwidth shared between services, after the gameplay reserve and protection padding
	int32 LastDistributionBudgetKbps = 0;

	// The amount of bandwidth to reserve during gameplay
	int32 ReservedGameplayBandwidthKbps = UE::BandwidthAllocatorInterface::DefaultReservedGameplayBandwidthKbps;

	// The minimum amount of bandwidth to reserve during gameplay
	int32 MinReservedGameplayBandwidthKbps = UE::BandwidthAllocatorInterface::DefaultMinReservedGameplayBandwidthKbps;

	// The Current amount of additional bandwidth being used to protect gameplay networking
	int32 GameplayBandwidthQualityPaddingKbps = 0;

	float GameplayPaddingReductionStartTime = 0.0f;

	// The most current scoring metrics from the local player to average against for threshold comparison
	UE::BandwidthAllocatorInterface::FGameplayBandwidthProtectionScoring CurrentGameplayNetworkingScore;

	// Reactive Bandwidth Window Measurements
	TArray<UE::BandwidthAllocatorInterface::FReactiveBandwidthWindowMeasurement> ReactiveBandwidthWindowList;
	int32 CurrentWindowIndex = 0;
	int32 PrevWindowIndex = -1;
	UE::BandwidthAllocatorInterface::EReactiveGameplayProtectionProbeStateDirection CurrentWindowProbeStateDirection = UE::BandwidthAllocatorInterface::EReactiveGameplayProtectionProbeStateDirection::DecreasingBandwidth;
	int32 CurrentWindowProbeStateBandwidthRatingSegment = 0;
	TArray<int32> BandwidthRatingThresholdKbpsList;
	double ReactiveProtectionBandwidthLimitKbps = 0.0;
	double CurrentBandwidthUsageKbps = 0.0;
	float BestAvgPing = 0.0f;
	float BestAvgPacketLoss = 0.0f;

	// The last frames 0-1 evaluation of gameplay performance to determine GameplayBandwidthQualityPaddingKbps
	float PreviousGameplayPerformanceProportion = 0.0f;

	// The Current 0-1 evaluation of gameplay performance to determine GameplayBandwidthQualityPaddingKbps
	float CurrentGameplayPerformanceProportion = 0.0f;

	// Score movement measured by the most recent EvaluateGameplayNetworkingPerformance
	float CurrentGameplayScoringDelta = 0.0f;

	// Incrementing Handle value for external services to track their FManagedService data within the allocator
	int32 NextServiceId = UE::BandwidthAllocatorInterface::InvalidServiceHandle;

	// Service Data Mapping
	TMap<UE::BandwidthAllocatorInterface::FServiceHandleID, FManagedService> TrackedServices;

	// Mapping of expected priorities to their calculated allotment of bandwidth
	TMap<UE::BandwidthAllocatorInterface::EBandwidthPriority, UE::BandwidthAllocatorInterface::FPriorityBucket> PriorityBucketMapping;

	// The allocator's perceived state of gameplay to consider for distribution
	UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState CurrentGameplayPriorityState = UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::IdleGameplay;

	// Broadcast whenever CurrentGameplayPriorityState changes, see SetDistributionGameplayState
	UE::BandwidthAllocatorInterface::FOnAllocatorStateChange OnAllocatorStateChange;

	// Broadcast with true once an activation has completed, and with false when it is torn down
	UE::BandwidthAllocatorInterface::FOnAllocatorReady OnAllocatorReadyCheck;

	// Mirrors the last OnAllocatorReadyCheck broadcast, so listeners that bind late still learn the state
	std::atomic<bool> bAllocatorReady = false;

	// Signups received while the allocator was inactive, merged by service name. Guarded by Mutex.
	TArray<UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData> PendingSignups;

	// Callbacks received before their service was registered. Guarded by Mutex.
	TMap<FString, UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback> PendingServiceCallbacks;

	// Randomized chance roll at activation to determine if the allocator should rollout for this client's launch
	float RolloutPercentage = 0.0f;

	// Telemetry counters (accumulated between analytics flushes)
	int32 TelemetryDecisionCount = 0;
	int32 TelemetryReallocationCount = 0;
	int32 TelemetryAllocatorErrors = 0;

	// Running sums for the gameplay protection averages (accumulated between analytics flushes, one sample per Tick)
	double TelemetryGameplayScoreSum = 0.0;
	double TelemetryGameplayScoreDeltaSum = 0.0;
	double TelemetryGameplayPaddingKbpsSum = 0.0;
	int32 TelemetryGameplaySampleCount = 0;
	int32 TelemetryGameplayPaddingActiveCount = 0; //Count where additional gameplay padding is greater than 0
	int32 TelemetryGameplayScoreDeltaSampleCount = 0; // Count where ScoreDelta is non-zero

	// Running sums for the reactive protection averages (accumulated between analytics flushes, one sample per completed gameplay window)
	int32 TelemetryReactiveWindowCount = 0;
	double TelemetryReactiveTargetCapPercentSum = 0.0;
	int32 TelemetryReactiveTargetCapPercentSampleCount = 0; // Count where CapKbps was set
	double TelemetryReactiveTargetKbpsSum = 0.0;
	int32 TelemetryReactiveMaxRatingCount = 0;
	int32 TelemetryReactiveMinRatingCount = 0;
	TArray<int32> TelemetryReactiveRatingWindowCounts; // Indexed by rating
	double TelemetryReactivePingDiffSum = 0.0;
	int32 TelemetryReactivePingDiffSampleCount = 0;
	double TelemetryReactiveLowUsagePingSum = 0.0;
	int32 TelemetryReactiveLowUsageWindowCount = 0;
	double TelemetryReactiveWorseQualityPingSum = 0.0;
	int32 TelemetryReactiveWorseQualityWindowCount = 0;

	// Used to track the average bandwidth budget and actual usage for each service
	TMap<UE::BandwidthAllocatorInterface::FServiceHandleID, FBandwidthServiceAverageUsage> TelemetryAverageUsagePerService;

	// Timestamp of the last completed measurement (FPlatformTime::Seconds)
	double LastMeasurementTimeSec = 0.0;

	// Used to protect bAvailableBandwidthChanged, LastMeasurementTimeSec and LastBandwidthMeasurementBps when set from a measurement callback (potentially off-game-thread)
	mutable FTransactionallySafeCriticalSection BandwidthChangedMutex;

	// If true, the next Tick() will recalculate the available bandwidth and redistribute it to services (could have been changed by CVar modifications or Dynamic Bandwidth)
	bool bAvailableBandwidthChanged = true;

	// Set when the gameplay state changes, so the next Tick() recalculates the cap with the proportion for the new state.
	// Atomic because SetDistributionGameplayState holds Mutex, and BandwidthChangedMutex must be taken before Mutex.
	std::atomic<bool> bGameplayStateChangedSinceCapUpdate = false;

	// If non-zero, a Measurement was successfully made and can be used as the basis for useable bandwidth, otherwise the default or override can be used
	uint64 LastBandwidthMeasurementBps = 0;

	// Toggle locks to prevent logspam and protect telemetry errors from per frame counts
	bool bCanPriorityBucketBandwidthCapErrorLog = true;

	// Toggled when a state change occurs (such as Idle -> Gameplay) which means we should push a Service Bandwidth Callback even if the bandwidth value is the same
	bool bForceServiceBandwidthCallback = true;

	// Central config that other configs pass into, and BandwidthAllocator reads from
	FBandwidthAllocatorDefinedConfig DefinedConfig;

	// Optional config driven by game code which can be used to override CVar settings (e.g for Cohort based testing configurations)
	FBandwidthAllocatorDynamicConfig CachedDynamicConfig;

	// Only used when CSV_PROFILER_STATS is set
	int32 CsvPreviousDecisionCount = 0;
	int32 CsvPreviousReallocationCount = 0;
	int32 CsvPreviousAllocatorErrors = 0;
	bool bCSVMetadataSet = false;

	// Delegate to be triggered when rollout CVars are set
	UE::BandwidthAllocatorInterface::FOnCVarSetSubscription CVarSubscriptionDelegate;

	// Subscription to IModularFeatures, used to bind the MeasurementTool
	FDelegateHandle ModularFeatureRegisteredHandle;

	// The measurement tool this instance last bound to, so a tool is never bound twice
	IBandwidthMeasurementToolFeature* BoundMeasurementTool = nullptr;

	// Handle to track GameInstance start binding for OnClientGameInstanceStarted
	FDelegateHandle GameInstanceStartHandle;

	// Manages whether the subsystem has been activated to prevent duplicate activation and tear down
	bool bAllocatorActive = false;

	// members used to handle PIE edge cases
#if WITH_EDITOR
	void HandlePIEStarted(UGameInstance* GameInstance);
	void HandleEndPlayMap();

	FDelegateHandle PIEStartedHandle;
	FDelegateHandle EndPlayMapHandle;
#endif //WITH_EDITOR

	friend class UDownlinkBandwidthServiceConfig;
	friend struct UE::DownlinkBandwidthAllocator::Tests::FBandwidthAllocatorTestFixture;
	friend struct UE::DownlinkBandwidthAllocator::Tests::FDownlinkBandwidthAllocatorTestAccessor;
};

USTRUCT()
struct FBandwidthServiceInitialConfigData
{
	GENERATED_BODY()

public:
	FBandwidthServiceInitialConfigData() {};
	~FBandwidthServiceInitialConfigData() {};

	UPROPERTY(Config)
	FString ServiceName;

	UPROPERTY(Config)
	bool bActiveConnection = false;

	// The allocator will prefer the minimum between this and the distributed bandwidth,
	// and is intended for usage with items such as write protection.
	UPROPERTY(Config)
	int32 BandwidthThrottleLimitInKbps = 0;

	// This will be preferred over the distributed bandwidth, if the distribution
	// is too low and if the bandwidth is available. Can lead to starvation.
	UPROPERTY(Config)
	int32 GuaranteedBandwidthInKbps = 0;

	// Config String to identify applicable enum value
	UPROPERTY(Config)
	FString GameplayPriorityString;

	// Config String to identify applicable enum value
	UPROPERTY(Config)
	FString IdlePriorityString;
};

UCLASS(config = Engine, MinimalAPI)
class UDownlinkBandwidthServiceConfig : public UObject
{
	GENERATED_BODY()

public:
	UDownlinkBandwidthServiceConfig() {};

	UE_API virtual void PostReloadConfig(class FProperty* PropertyThatWasLoaded) override;

	UPROPERTY(Config)
	TArray<FBandwidthServiceInitialConfigData> ConfiguredServices;
};

#undef UE_API
