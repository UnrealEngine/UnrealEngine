// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Containers/Ticker.h"
#include "CoreMinimal.h"

#define UE_API DOWNLINKBANDWIDTHMANAGER_API
#define UE_INVALID_BANDWIDTH_SERVICE_HANDLE -1

#include "ProfilingDebugging/CsvProfilerConfig.h"

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthManager, Log, All);
UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthManagerReactiveGameplay, Log, All);

#if CSV_PROFILER_STATS
#include "ProfilingDebugging/CsvProfiler.h"
CSV_DECLARE_CATEGORY_MODULE_EXTERN(DOWNLINKBANDWIDTHMANAGER_API, BandwidthAllocator);
#endif

// Usage for this callback will receive a parameter in Kbps
using FOnBandwidthUpdate = TUniqueFunction<void(int32&&)>;

// Forward Declared classes
class UDownlinkBandwidthSignupConfig;
class UDownlinkBandwidthAllocatorSubsystem;
class IBandwidthMeasurementToolFeature;
struct FBandwidthAllocatorConfigPreset;
class IModularFeature;
namespace UE::DownlinkBandwidthAllocator::Tests
{
	struct FBandwidthAllocatorTestFixture;
	struct FEngineTestBandwidthAllocatorTestFixture;
	struct FDownlinkBandwidthManagerTestAccessor;
}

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

	DECLARE_MULTICAST_DELEGATE(FOnCVarSetSubscription);

	DECLARE_MULTICAST_DELEGATE(FOnManagerPreTick);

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

		// The manager will prefer the minimum between this and the distributed bandwidth, 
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

	// Conversion value for Kb to bytes
	constexpr int32 KilobitsToBytesConversionValue = 1000 / 8;

	// Smallest value to report back to services when bandwidth is being throttle for gameplay
	constexpr int32 MinimumEnforcementBandwidthKbps = 1;

	// Bandwidth reserved during gameplay before any configuration is applied
	constexpr int32 DefaultReservedGameplayBandwidthKbps = 10000;

	// Floor for the gameplay reserve before any configuration is applied
	constexpr int32 DefaultMinReservedGameplayBandwidthKbps = 500;

	// Callback used when EBandwidthDistributionPriorityState changes.
	using FOnPriorityStateChange = TFunction<void(UE::BandwidthManager::EBandwidthDistributionPriorityState)>;

	// Returns the enumerator name, such as "HighPriority". Config presets use the same names for service priorities.
	UE_API FString LexToString(EBandwidthPriority Value);
}

// The single list of config fields as Field(Type, Name).
// Expanded to declare FBandwidthAllocatorDynamicConfig and FBandwidthAllocatorDefinedConfig, and wherever code needs every field by name, such as applying overrides and importing ini presets.
#define UE_DLBW_CONFIG_FIELDS(Field) \
	Field(bool, EnableEnforceBandwidth) \
	Field(float, BandwidthProportionToUse) \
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

	FManagedService(FOnBandwidthUpdate&& CallBack)
		: bActiveConnection(false),
		ConfigData(),
		AllotedBandwidthKbps(0),
		BandwidthUtilizedByServiceKbps(0),
		OnBandwidthUpdate(MoveTemp(CallBack)) {
	};

	FManagedService(FManagedService&&) = default;
	FManagedService& operator=(FManagedService&&) = default;

	FString ServiceName;
	bool bActiveConnection;
	UE::BandwidthManager::FManagedServiceConfigurableData ConfigData;
	int32 AllotedBandwidthKbps;
	int32 BandwidthUtilizedByServiceKbps;
	/** Callback for subscriber to handle the new allotment, reported back in Kbps. Owned by value so the TUniqueFunction's captured state remains valid for the lifetime of this service entry. */
	FOnBandwidthUpdate OnBandwidthUpdate;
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
};

struct FBandwidthServiceSnapshot
{
	int32 ServiceID = UE_INVALID_BANDWIDTH_SERVICE_HANDLE;
	FString ServiceName;
	int32 AllotedBandwidthKbps = 0;
	int32 BandwidthUtilizationKbps = 0;
};

class FDownlinkBandwidthManager
{

public:
	UE_NONCOPYABLE(FDownlinkBandwidthManager);

	FDownlinkBandwidthManager();
	~FDownlinkBandwidthManager();
	// --- Singleton access ---
	UE_API static FDownlinkBandwidthManager* Get();

	// This should only be called by FDownlinkBandwidthManagerModule
	UE_API static void CreateSingleton();

	// This should only be called by FDownlinkBandwidthManagerModule
	UE_API static void DestroySingleton();

	// Allows for logging output of FDownlinkBandwidthManager, enabled via CVarDLBWEnableBandwidthLogging
	void Log(bool bPrint);

protected:
	// Is the manager configured to enforce bandwidth allocation? False means 'dark mode' and so allocations would not be applied
	UE_API bool IsEnforcementEnabled() const;

	UE_API const FBandwidthAllocatorDefinedConfig& GetDefinedConfig() const;

	// Check to see if the probability check for roll out has passed/failed
	UE_API static bool HasLocalUserPassedRolloutCheck();

	// Check to see if the probability check for roll out has passed/failed and Enforcement is enabled
	UE_API static bool HasValueEnforcementPassed();

	// --- Lifecycle (called by module) ---
	UE_API void Initialize();
	UE_API void Shutdown();

	// Core logic loop that checks for config changes, distributes bandwidth and updates telemetry tracking
	// Public so UnitTests can drive a re-evaluation without waiting for the polling tick.
	UE_API void Tick();

	/**
	 * Returns the manager to the state a freshly constructed one holds, keeping the polling tick,
	 * the measurement tool binding and every registered delegate.
	 * Unregisters every registered service as well
	 */
	UE_API void ResetInternalState();

	/**
	 * Clears the gameplay protection state that depends on the connected server, both adaptive and reactive.
	 * Keeps registered services, the cap, config, measurements, the current bandwidth usage, and telemetry.
	 */
	UE_API void ResetForNewServerConnection();

	// Service Initialization and registration with Distribution Manager, FOnBandwidthUpdate will report back in Kbps 
	UE_API UE::BandwidthManager::FServiceHandleID RegisterMonitoredService(
		const FString& ServiceName,
		UE::BandwidthManager::FManagedServiceConfigurableData& ServiceConfigData,
		bool StartActive = false,
		FOnBandwidthUpdate&& Callback = nullptr);

	// Removes service from manager considerations and invalidates ServiceID after
	UE_API void UnregisterMonitoredService(UE::BandwidthManager::FServiceHandleID& ServiceID);

	// Applies a full config refresh (e.g. from hotfix) to an already registered service. Does not alter active state.
	UE_API void UpdateServiceConfig(const UE::BandwidthManager::FServiceHandleID& ServiceID, const UE::BandwidthManager::FManagedServiceConfigurableData& NewConfigData);

	// Updates a currently registered system's allocation callback
	UE_API void UpdateServiceAllocationCallback(const UE::BandwidthManager::FServiceHandleID& ServiceID, FOnBandwidthUpdate&& AllocationCallback);

	// Determines if service should be considered for distribution
	UE_API void SetActivationForService(const UE::BandwidthManager::FServiceHandleID& ServiceID, bool ActiveState);

	// Updates Service's Configurable GuaranteedAvailableBandwidthInKbps
	UE_API void UpdateServiceGuaranteedAvailableBandwidth(const UE::BandwidthManager::FServiceHandleID& ServiceID, int32 NewCap);

	// Updates Service's Configurable BandwidthThrottleLimitInKbps
	UE_API void UpdateServiceBandwidthThrottleLimit(const UE::BandwidthManager::FServiceHandleID& ServiceID, int32 NewThrottle);

	// Changes the associated Services Priority according to the priority state
	UE_API void ChangeServicePriority(const UE::BandwidthManager::FServiceHandleID& ServiceID, UE::BandwidthManager::EBandwidthPriority NewPriority, UE::BandwidthManager::EBandwidthDistributionPriorityState PriorityState);

	// Updates Service's utilized bandwidth amount
	UE_API void UpdateServiceUtilizationBandwidth(const UE::BandwidthManager::FServiceHandleID& ServiceID, int32 NewUtilizationAmountKbps);

	// Ways for the game to communicate back or check to see what priority distribution pattern the manager is in
	UE_API void SetDistributionGameplayState(UE::BandwidthManager::EBandwidthDistributionPriorityState State);

	/**
	 * Register a callback to be fired when ever the EBandwidthDistributionPriorityState of the manager changes (see @SetDistributionGameplayState)
	 * 
	 * The callback will be called once with the currently EBandwidthDistributionPriorityState of the manager after which it will only be invoked
	 * when that state actually changes.
	 * 
	 * Make sure to clean things up before the callback becomes invalid by calling @UnregisterPriorityStateChangeCallback with the delegate handle
	 * returned by this method.
	 * 
	 * @param Callback	The callback to be invoked, see @UE::BandwidthManager::FOnPriorityStateChange
	 * @return			The delegate handle to use when calling @UnregisterPriorityStateChangeCallback
	 */
	UE_API FDelegateHandle RegisterPriorityStateChangeCallback(UE::BandwidthManager::FOnPriorityStateChange&& Callback);

	/**
	 * Used to unregister callbacks set via @RegisterPriorityStateChangeCallback
	 * @param Handle A handle to a previously registered delegate
	 */
	UE_API void UnregisterPriorityStateChangeCallback(FDelegateHandle Handle);
	
	// Sets the bandwidth Cap for the Manager to distribute across all services
	UE_API void SetIncomingBandwidthCap(int32 InKbps);

	// Sets the Gameplay bandwidth for the Manager to reserve during the gameplay state
	void SetGameplayBandwidthCap(int32 InKbps) { ReservedGameplayBandwidthKbps = InKbps; };

	// Sets the minimum Gameplay bandwidth for the Manager to reserve during the gameplay state
	void SetGameplayBandwidthCapMinimum(int32 InKbps) { MinReservedGameplayBandwidthKbps = InKbps; };

	// Returns true if using the prioritization configuration for Gameplay (allocating a reserved Gameplay Bandwidth to protect gameplay).
	UE_API bool IsUsingGameplayPrioritization();

	// Increments TelemetryAllocatorErrors so the manager can internally track overall correctness
	void TrackAllocationErrors() { TelemetryAllocatorErrors++; };

	// Adds a scoring series to the protection scoring history to be averaged and compared against internal thresholds to apply additional gameplay bandwidth padding
	UE_API void RecordGameplayBandwidthProtectionScoring(const UE::BandwidthManager::FGameplayBandwidthProtectionScoring& NewGameplayBandwidthScoring);

	// Query to find the Service handle assigned, by service name
	UE_API UE::BandwidthManager::FServiceHandleID GetServiceHandleByName(const FString& ServiceName);

	// Returns the number of registered services (for telemetry A/B population flags)
	UE_API int32 GetNumRegisteredServices() const;

	// Returns a snapshot of telemetry state for analytics reporting
	UE_API FBandwidthAllocatorTelemetry GetTelemetrySnapshot() const;

	// Returns a snapshot of all tracked services for debug display
	UE_API TArray<FBandwidthServiceSnapshot> GetServiceSnapshots() const;

	// Resets accumulated telemetry counters (called after analytics flush)
	UE_API void ResetTelemetryCounters();

	// Returns the timestamp (FPlatformTime::Seconds) of the last completed measurement, or 0 if none
	UE_API double GetLastMeasurementTimeSec() const;

	// Returns true if a bandwidth measurement is currently in progress
	UE_API bool IsMeasurementInProgress() const;

	// Requests a new bandwidth measurement (no-ops if one is already in progress or the tool is disabled)
	UE_API void RequestMeasurement();

	// Binds for Subscription when CVar values get set/changed
	UE_API FDelegateHandle BindToCVarSubscription(TFunction<void()> CallBack);

	// Removes Delegate Callback for CVarSubscriptionDelegate
	UE_API void UnbindToCVarSubscription(FDelegateHandle& Handle);

	// Sets DefinedConfig to the values defined by CVars/Hotfixes
	UE_API void UpdateDefinedConfigFromCVars();

	// Caches this struct internally as the DynamicConfig, but doesn't update DefinedConfig
	UE_API void SetDynamicConfig(const FBandwidthAllocatorDynamicConfig& DynamicConfigStruct);

	// For each property in the DynamicConfig, if it's Set to a valid value, copy it over the one in DefinedConfig
	// This allows Game-code defined DynamicConfig to take precedence over the CVars (only if GEnableDynamicConfig is true)
	UE_API void UpdateDefinedConfigFromDynamicConfig();

	// Delegate binding to allow for any pre-tick operations that are needed
	UE_API FDelegateHandle BindToPreTick(TFunction<void()> Callback);

	UE_API void UnbindFromPreTick(FDelegateHandle Handle);

	// Call after UDownlinkBandwidthManagerConfig::ConfigPresets reloads. The DefinedConfig refreshes on the next Tick.
	void MarkConfigPresetsChanged();

private:
#if CSV_PROFILER_STATS
	// Emits allocator state, per-tick deltas, and measurement data to the CSV profiler
	void UpdateCsvStats();

	// Writes bandwidth configuration to CSV metadata, emitting only the values that changed
	void UpdateCsvMetadata();
#endif
	// Sorts TrackedServices in ascending priority for the current gameplay priority state. Expects Mutex to be held.
	void SortTrackedServicesByPriority();

	// Sets CurrentBandwidthUsageKbps to the sum of the utilization each tracked service reported. Expects Mutex to be held.
	void RecalculateCurrentBandwidthUsage();

	// Source of Bandwidth Assignment
	void CalculatePriorityBucketsAndDistributeBandwidth();

	// Calculates the bandwidth limits for each Reactive Bucket
	void UpdateReactiveRatingThresholds();

	// Helper function to get priority based on CurrentGameplayPriority
	UE::BandwidthManager::EBandwidthPriority GetPriorityValueForService(const FManagedService& MonitoredService) const;

	// Helper function to get the current available bandwidth to distribute based on gameplay state
	int32 GetCurrentMaxAvailableBandwidthInBytes();

	// Broadcast function for CVarSubscriptionDelegate that can be called without exposure
	friend void BroadcastCVarSubscription();

	// Helper to calculate Difference of Gameplay Protection Scoring, always returns a positive 0-1 difference
	float GetGameplayProtectionScoringDifference() const;

	// Determines the preferred degradation score metric to use for gameplay protection, value will be 0-1
	float CalculateGameplayDegradationScore() const;

	// Calculates the amount of gameplay protection padding to reserve from bandwidth
	void EvaluateGameplayNetworkingPerformance();

	// Adds one sample to the gameplay protection telemetry averages.
	void AccumulateGameplayProtectionTelemetry();

	// Adds one completed reactive window to the reactive protection telemetry. bPingDiffEvaluated is false when the window skipped the network quality comparison.
	// bDecreasedForWorseQuality is true when the comparison found worse quality and the decision stepped the rating down.
	void AccumulateReactiveProtectionTelemetry(const UE::BandwidthManager::FReactiveBandwidthWindowMeasurement& CompletedWindow, bool bPingDiffEvaluated, bool bDecreasedForWorseQuality);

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
	// Exported so the automation tests can drive it with a controlled time.
	UE_API void CalculateReactiveGameplayBandwidth(float CurrentPing, float CurrentPacketLoss, double CurrentTime);

	// Returns the reactive windows and probe state to how Initialize leaves them
	void ResetReactiveState();

	// Writes the Reactive Gameplay Protection ratings, windows, and probe direction to their own debug display category
	void LogReactiveGameplayProtection(bool bPrint);

	// Sends the services, priority buckets and budget from the most recent distribution to their own debug display category
	void PublishAllocationSnapshot();

	// For each property in Overrides that is set, copy it over the one in DefinedConfig
	void ApplyOverridesToDefinedConfig(const FBandwidthAllocatorDynamicConfig& Overrides);

	// Applies the UDownlinkBandwidthManagerConfig preset that net.DLBW.ConfigPreset selects on top of DefinedConfig
	void UpdateDefinedConfigFromConfigPreset();

	// Returns the UDownlinkBandwidthManagerConfig preset that net.DLBW.ConfigPreset names, or nullptr when the name is empty or matches no preset
	const FBandwidthAllocatorConfigPreset* FindSelectedConfigPreset() const;

	// Returns the connection cap override in effect: the selected preset's CapOverrideKbps if positive, otherwise net.DLBW.CapOverrideKbps. 0 means no override.
	int32 GetCapOverrideKbps() const;

	// Returns the selected preset's DisableGameplayReserveBudget if set, otherwise net.DLBW.DisableGameplayReserveBudget
	bool IsGameplayReserveBudgetDisabled() const;

	// Returns the config the service registered with, with the selected preset's override for that service name applied on top
	UE::BandwidthManager::FManagedServiceConfigurableData GetConfigurableDataFromServiceOrOverride(const FManagedService& Service) const;

	// Compare the CurrentWindow's Ping/PacketLoss stats against Best and determine if the network quality is better, worse or equal. Updates the Diff stats in CurrentWindow.
	UE::BandwidthManager::ENetworkQualityDifference CalculateNetworkQualityChange(UE::BandwidthManager::FReactiveBandwidthWindowMeasurement& CurrentWindow, float InBestAvgPing, float InBestAvgPacketLoss);

	mutable FTransactionallySafeCriticalSection Mutex;

	// Handle for the polling tick
	FTSTicker::FDelegateHandle TickHandle;

	// The hard cap used for determining bandwidth distribution
	int32 CapKbps = 0;

	// The budget the most recent DistributeBandwidth shared between services, after the gameplay reserve and protection padding
	int32 LastDistributionBudgetKbps = 0;

	// The amount of bandwidth to reserve during gameplay
	int32 ReservedGameplayBandwidthKbps = UE::BandwidthManager::DefaultReservedGameplayBandwidthKbps;

	// The minimum amount of bandwidth to reserve during gameplay
	int32 MinReservedGameplayBandwidthKbps = UE::BandwidthManager::DefaultMinReservedGameplayBandwidthKbps;

	// The Current amount of additional bandwidth being used to protect gameplay networking
	int32 GameplayBandwidthQualityPaddingKbps = 0;

	float GameplayPaddingReductionStartTime = 0.0f;

	// The most current scoring metrics from the local player to average against for threshold comparison
	UE::BandwidthManager::FGameplayBandwidthProtectionScoring CurrentGameplayNetworkingScore;

	// Reactive Bandwidth Window Measurements
	TArray<UE::BandwidthManager::FReactiveBandwidthWindowMeasurement> ReactiveBandwidthWindowList;
	int32 CurrentWindowIndex = 0;
	int32 PrevWindowIndex = -1;
	UE::BandwidthManager::EReactiveGameplayProtectionProbeStateDirection CurrentWindowProbeStateDirection = UE::BandwidthManager::EReactiveGameplayProtectionProbeStateDirection::DecreasingBandwidth;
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

	// Incrementing Handle value for external services to track their FManagedService data within the manager
	int32 NextServiceId = UE_INVALID_BANDWIDTH_SERVICE_HANDLE;

	// Service Data Mapping
	TMap<UE::BandwidthManager::FServiceHandleID, FManagedService> TrackedServices;

	// Mapping of expected priorities to their calculated allotment of bandwidth
	TMap<UE::BandwidthManager::EBandwidthPriority, UE::BandwidthManager::FPriorityBucket> PriorityBucketMapping;

	// The Managers perceived state of gameplay to consider for distribution
	UE::BandwidthManager::EBandwidthDistributionPriorityState CurrentGameplayPriorityState = UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay;

	// Since this delegate will only ever be used inside of Mutex locks there is no need to use the thread safe version.
	DECLARE_MULTICAST_DELEGATE_OneParam(FPriorityStateChangeDelegate, UE::BandwidthManager::EBandwidthDistributionPriorityState);
	// An event that is broadcast when ever the internal EBandwidthDistributionPriorityState changes, see @SetDistributionGameplayState
	FPriorityStateChangeDelegate PriorityStateChangeDelegate;

	// Randomized chance roll at initialization to determine if the manager should rollout for this client's launch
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

	// Timestamp of the last completed measurement (FPlatformTime::Seconds)
	double LastMeasurementTimeSec = 0.0;

	// Used to protect bAvailableBandwidthChanged, LastMeasurementTimeSec and LastBandwidthMeasurementBps when set from a cvar callback (potentially off-game-thread)
	mutable FTransactionallySafeCriticalSection BandwidthChangedMutex;

	// If true, the next Tick() will recalculate the available bandwidth and redistribute it to services (could have been changed by CVar modifications or Dynamic Bandwidth)
	bool bAvailableBandwidthChanged = true;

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

#if CSV_PROFILER_STATS
	int32 CsvPreviousDecisionCount = 0;
	int32 CsvPreviousReallocationCount = 0;
	int32 CsvPreviousAllocatorErrors = 0;

	bool bCSVMetadataSet = false;
#endif

	// Delegate to be triggered when rollout CVars are set
	UE::BandwidthManager::FOnCVarSetSubscription CVarSubscriptionDelegate;

	// Delegate to allow any pre-tick operations needed by dependent systems
	UE::BandwidthManager::FOnManagerPreTick OnPreTickDelegate;

	// Subscription to IModularFeatures, used to bind the MeasurementTool
	FDelegateHandle ModularFeatureRegisteredHandle;

	friend class UDownlinkBandwidthManagerConfig;
	friend class UDownlinkBandwidthAllocatorSubsystem;
	friend struct UE::DownlinkBandwidthAllocator::Tests::FBandwidthAllocatorTestFixture;
	friend struct UE::DownlinkBandwidthAllocator::Tests::FEngineTestBandwidthAllocatorTestFixture;
	friend struct UE::DownlinkBandwidthAllocator::Tests::FDownlinkBandwidthManagerTestAccessor;
};

#undef UE_API
