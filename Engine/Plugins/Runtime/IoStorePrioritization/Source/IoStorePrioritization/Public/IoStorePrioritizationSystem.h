// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Async/Mutex.h"
#include "Containers/Ticker.h"
#include "IO/IoChunkLifecycleSink.h"
#include "IO/IoChunkMetadataSink.h"
#include "IO/IoDispatcher.h"
#include "IO/IoDispatcherPrioritizer.h"
#include "IoStorePriorityExpressionEvaluator.h"
#include "IoStorePriorityRule.h"
#include "Misc/CoreDelegates.h"

#include <atomic>

namespace UE::IoStore
{

/** Statistics tracking for prioritization system */
struct FIoStorePriorityStats
{
	int32 PriorityUpdatesPerSecond = 0;
	int32 RuleEvaluationsPerSecond = 0;
	float AverageEvaluationTimeMs = 0.0f;
};

/** Compiled priority rule with runtime state */
struct FIoStoreCompiledPriorityRule
{
	FString Name;
	FString Expression; // Original expression string (for debugging)
	FIoStoreCompiledExpression Condition;
	int32 BasePriority;
	int32 PriorityBoost;
	int32 Order;
	bool bEnabled;
	bool bContinueRules;
	FString Category;
	FString Description;
	TArray<FName> RequiredMetadataKeys;

	// Runtime stats
	int32 MatchCount = 0;
	double TotalEvaluationTime = 0.0;
	int32 SkippedDueToMissingMetadata = 0;
};

/** Configuration for prioritization system */
struct FIoStorePrioritizationConfig
{
	/** Whether the prioritization system is enabled (set to false for regression testing) */
	bool bEnabled = true;

	/**
	 * How often to ask the IoDispatcher to re-evaluate priorities for in-flight requests
	 * (seconds). The plugin's Tick sets the dispatcher's update flag at this cadence.
	 * Set to 0 to disable periodic updates (game code can still call
	 * IIoDispatcherPrioritizer::RequestPriorityUpdate() explicitly).
	 */
	float UpdateInterval = 0.1f;

	/** Whether to enable verbose per-rule-match debug logging. Off by default. */
	bool bEnableDebugLogging = false;

	/** Whether to track analytics */
	bool bEnableAnalytics = true;
};

/** Metadata provider interface - implement this to provide game-specific context */
class IIoStoreMetadataProvider
{
public:
	virtual ~IIoStoreMetadataProvider() = default;

	virtual TMap<FName, FIoStorePriorityValue> GetPlayerContext() const = 0;
	virtual TMap<FName, FIoStorePriorityValue> GetAssetContext(const FIoChunkId& ChunkId) const = 0;
	virtual TMap<FName, FIoStorePriorityValue> GetSystemContext() const = 0;
};

/**
 * Manages dynamic prioritization of IoStore requests using expression-based rules.
 *
 * Implements two engine-internal Core interfaces:
 *   - IIoDispatcherPrioritizer: the IoDispatcher Run loop calls GetPriority() to
 *     compute priorities for in-flight requests. The dispatcher owns the in-flight
 *     list — this system is a stateless evaluator with respect to request lifecycle.
 *   - IIoChunkMetadataSink: backing store for chunk metadata pushed via
 *     UE::IoStore::AddChunkMetadata / RemoveChunkMetadata (Core public API).
 *
 * Tick role: periodically calls IIoDispatcherPrioritizer::RequestPriorityUpdate()
 * to ask the dispatcher to re-scan in-flight requests, plus a registry-purge
 * safety net and analytics reset.
 */
class FIoStorePrioritizationSystem
	: public FTSTickerObjectBase
	, public IIoDispatcherPrioritizer
	, public IIoChunkMetadataSink
	, public IIoChunkLifecycleSink
{
public:
	FIoStorePrioritizationSystem();
	~FIoStorePrioritizationSystem();

	/** Initialize with priority rules. */
	void Initialize(const TArray<FIoStorePriorityRule>& Rules, const FIoStorePrioritizationConfig& Config = FIoStorePrioritizationConfig());

	/**
	 * Initialize with rules loaded from default config section.
	 * Loads rules from the [DefaultPrioritizationRules] section of the
	 * IoStorePrioritization config branch (e.g. DefaultIoStorePrioritization.ini).
	 */
	void Initialize(const FIoStorePrioritizationConfig& Config = FIoStorePrioritizationConfig());

	/** Load prioritization rules from a config section. */
	TArray<FIoStorePriorityRule> LoadPrioritizationRulesFromConfig(const FString& ConfigSection);

	/** Shutdown and cleanup. Unregisters from both Core interfaces. */
	void Shutdown();

	/** Hot-reload rules without restarting */
	void ReloadRules(const TArray<FIoStorePriorityRule>& Rules);

	/** Update configuration at runtime */
	void UpdateConfig(const FIoStorePrioritizationConfig& NewConfig);

	/** Set custom metadata provider for game-specific context */
	void SetMetadataProvider(TSharedPtr<IIoStoreMetadataProvider> Provider);

	/**
	 * Add a metadata provider to the internal composite provider.
	 * Useful for adding game-specific providers (e.g. World provider) after initialization.
	 */
	IOSTOREPRIORITIZATION_API void AddMetadataProvider(TSharedPtr<IIoStoreMetadataProvider> Provider);

	// IIoDispatcherPrioritizer
	virtual int32 GetPriority(const FIoChunkId& ChunkId, int32 CurrentPriority) override;

	// IIoChunkMetadataSink
	virtual void AddChunkMetadata(const FIoChunkId& ChunkId, TConstArrayView<FChunkMetadataEntry> Metadata) override;
	virtual void RemoveChunkMetadata(const FIoChunkId& ChunkId) override;
	virtual bool GetChunkMetadata(const FIoChunkId& ChunkId, TMap<FName, FChunkMetadataValue>& OutValues) const override;

	// IIoChunkLifecycleSink — generic "chunk's I/O finished" hook. Today we
	// just forward to RemoveChunkMetadata, but the entry point stays generic
	// so backends never name "metadata".
	virtual void OnChunkCompleted(const FIoChunkId& ChunkId) override;

	/** FTSTickerObjectBase interface - automatically called by FTSTicker */
	virtual bool Tick(float DeltaTime) override;

	/** Get current statistics */
	IOSTOREPRIORITIZATION_API FIoStorePriorityStats GetStats() const;

	/**
	 * Whether rule evaluation in GetPriority is active for this instance.
	 *
	 * Initialized from FIoStorePrioritizationConfig::bEnabled and changed at runtime
	 * by the IoStore.PrioritizationEnabled listener in FIoStorePrioritizationModule.
	 * When disabled, GetPriority returns the request's own priority.
	 */
	bool IsEnabled() const { return bEnabled; }

	/**
	 * Thread safe; takes effect on the next GetPriority call. Disabling can't restore
	 * priorities already assigned to queued requests, because the dispatcher only
	 * passes the current priority.
	 */
	void SetEnabled(bool bInEnabled);

	/** Dump debug information to log */
	IOSTOREPRIORITIZATION_API void DumpDebugInfo() const;

private:
	/** Build metadata map for expression evaluation (request + chunk + cached provider data) */
	TMap<FName, FIoStorePriorityValue> BuildRequestMetadata(int32 CurrentPriority, const FIoChunkId& ChunkId) const;

	/** Get request-specific metadata (just Request.Priority — the dispatcher owns the request, we don't see its other fields) */
	TMap<FName, FIoStorePriorityValue> GetRequestMetadata(int32 CurrentPriority) const;

	/** Get chunk-specific metadata (Chunk.Type) */
	TMap<FName, FIoStorePriorityValue> GetChunkSyntheticMetadata(const FIoChunkId& ChunkId) const;

	/** Load rules and compile expressions */
	void LoadRules(const TArray<FIoStorePriorityRule>& RuleRows);

	/** Update analytics counters */
	void UpdateAnalytics();

#if !UE_BUILD_SHIPPING
	/** Populate on-screen messages with rule analytics (delegate callback) */
	void DisplayRules(FCoreDelegates::FSeverityMessageMap& OutMessages) const;

	FDelegateHandle OnScreenRulesDisplayHandle;
#endif

	/** Expression evaluator */
	FIoStorePriorityExpressionEvaluator Evaluator;

	/** Compiled priority rules, sorted by order */
	TArray<FIoStoreCompiledPriorityRule> Rules;

	/** Mutex for thread-safe rule access */
	mutable FCriticalSection RulesMutex;

	/** Configuration */
	FIoStorePrioritizationConfig Config;

	/**
	 * Whether the system is enabled / initialized. Read from the HTTP
	 * dispatcher thread (in GetPriority) and written from the game thread
	 * (Initialize / Shutdown). Atomic so the read/write race during the
	 * Initialize handoff is well-defined under the C++ memory model.
	 *
	 * bEnabled is also written by SetEnabled from the IoStore.PrioritizationEnabled
	 * listener in FIoStorePrioritizationModule.
	 */
	std::atomic<bool> bEnabled		{ true };
	std::atomic<bool> bInitialized	{ false };

	/** Lets GetPriority skip metadata building while no rule could match. */
	std::atomic<int32> NumEnabledRules { 0 };

	/**
	 * Caches data from the given IIoStoreMetadataProvider, refreshed at most once a second.
	 * Provides thread-safe access to the data.
	 */
	class FCachedMetadata
	{
	public:
		/** Sets the provider the cache reads from and forces a refresh on the next AppendTo. */
		void SetProvider(TSharedPtr<IIoStoreMetadataProvider> InProvider);

		TSharedPtr<IIoStoreMetadataProvider> GetProvider();

		/**
		 * Appends the cached player and system context to OutMetadata.
		 * Note that the cache may be refreshed if enough time has passed.
		 * Appends nothing when no provider is set.
		 * @return the provider the context came from, for per-chunk queries outside the lock; null when none is set.
		 */
		TSharedPtr<IIoStoreMetadataProvider> AppendTo(TMap<FName, FIoStorePriorityValue>& OutMetadata);

	private:
		TSharedPtr<IIoStoreMetadataProvider> Provider;

		TMap<FName, FIoStorePriorityValue> PlayerContext;
		TMap<FName, FIoStorePriorityValue> SystemContext;

		double LastUpdateTime = 0.0;

		/** Guards all of the members above. */
		FMutex Mutex;
	};
	mutable FCachedMetadata MetadataCache;

	/** Last time we asked the dispatcher to re-evaluate priorities */
	double LastPriorityUpdateRequestTime = 0.0;

	/** Last time the registry was purged of stale entries (safety-net) */
	double LastPurgeTime = 0.0;

	/** Analytics counters */
	int32 PriorityUpdatesThisSecond = 0;
	int32 RuleEvaluationsThisSecond = 0;
	double LastAnalyticsReset = 0.0;
	double TotalEvaluationTime = 0.0;
	int32 TotalEvaluations = 0;
};

} // namespace UE::IoStore
