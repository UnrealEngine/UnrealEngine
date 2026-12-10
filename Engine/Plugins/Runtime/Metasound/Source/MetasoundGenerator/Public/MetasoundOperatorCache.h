// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioDefines.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundGenerator.h"
#include "Misc/Guid.h"
#include "HAL/CriticalSection.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Tasks/Pipe.h"
#include "Tasks/Task.h"
#include "Templates/UniquePtr.h"

#define UE_API METASOUNDGENERATOR_API

#ifndef METASOUND_OPERATORCACHEPROFILER_ENABLED
#define METASOUND_OPERATORCACHEPROFILER_ENABLED COUNTERSTRACE_ENABLED
#endif
namespace Metasound
{
#if METASOUND_OPERATORCACHEPROFILER_ENABLED
	namespace Engine
	{
		class FOperatorCacheStatTracker;

#if CSV_PROFILER
		void RecordOperatorStat(const FTopLevelAssetPath& InAssetPath, int32 CategoryIndex, int32 Value, ECsvCustomStatOp StatOp);
		void RecordOperatorStat(const FTopLevelAssetPath& InAssetPath, int32 CategoryIndex, float Value, ECsvCustomStatOp StatOp);
		void RecordOperatorStat(const FTopLevelAssetPath& InAssetPath, int32 CategoryIndex, double Value, ECsvCustomStatOp StatOp);
#endif // CSV_PROFILER
	} // namespace Engine

	namespace OperatorPoolPrivate
	{
		class FWindowedHitRate
		{
		public:
			// ctor
			FWindowedHitRate();
			void Update();
			void AddHit();
			void AddMiss();
	
		private:
			struct IntermediateResult
			{
				uint32 NumHits = 0;
				uint32 Total = 0;
				float TTLSeconds;
			};
	
			TArray<IntermediateResult> History;
	
			uint32 CurrHitCount = 0;
			uint32 CurrTotal = 0;
			uint32 RunningHitCount = 0;
			uint32 RunningTotal = 0;
	
			float CurrTTLSeconds = 0.f;
	
			uint64 PreviousTimeCycles = 0;
			bool bIsFirstUpdate = true;
	
			void FirstUpdate();
			void SetWindowLength(const float InNewLengthSeconds);
			void ExpireResult(const IntermediateResult& InResultToExpire);
			void TickResults(const float DeltaTimeSeconds);
	
		};
	} // namespace OperatorPoolPrivate
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED


	struct FOperatorPoolSettings
	{
		uint32 MaxNumOperators = 64;

		/** The audio device that owns the pool. */
		Audio::FDeviceId DeviceId = static_cast<Audio::FDeviceId>(INDEX_NONE);
	};


	// Data required to build an operator without immediately playing it
	struct FOperatorBuildData
	{
		FGeneratorInitParams InitParams;
		Frontend::FGraphRegistryKey RegistryKey;
		FGuid AssetClassID;
		int32 NumInstances;

		// If true, touches existing assets and only builds remaining number if required
		bool bTouchExisting = false;

		FOperatorBuildData() = delete;
		UE_API FOperatorBuildData(
			  FGeneratorInitParams&& InInitParams
			, Frontend::FGraphRegistryKey InRegistryKey
			, FGuid InAssetID
			, int32 InNumInstances = 1
			, bool bInTouchExisting = false
		);

	}; // struct FOperatorPrecacheData

	// Provides additional debug context for the operator the pool is interacting with.
	struct FOperatorContext
	{
		// Path to underlying graph asset
		FTopLevelAssetPath GraphAssetPath;

		// Path to asset with given operator (presets have different paths than graph asset)
		FTopLevelAssetPath AssetPath;

		static UE_API FOperatorContext FromInitParams(const FGeneratorInitParams& InParams);
	};

	/** Operator counts of one pool entry, read under one lock. Operators older than their graph's latest invalidation are left out. */
	struct FOperatorPoolEntryCounts
	{
		int32 NumPooled = 0;

		/** Claimed by playing voices. Voices return them when they finish. */
		int32 NumClaimed = 0;

		/** Queued or building. */
		int32 NumBuilding = 0;
	};

	// Pool of re-useable metasound operators to be used / put back by the metasound generator
	// operators can also be pre-constructed via the UMetasoundCacheSubsystem BP api.
	class FOperatorPool : public TSharedFromThis<FOperatorPool>
	{
	public:

		UE_API FOperatorPool(FOperatorPoolSettings InSettings = { });
		UE_API ~FOperatorPool();

		/** Returns the current invalidation generation. Every pool shares one generation. Any thread. */
		static UE_API uint64 GetGeneration();

		UE_API FOperatorAndInputs ClaimOperator(const FOperatorPoolEntryID& InOperatorID, const FOperatorContext& InContext);

		/**
		 * Claims a pooled operator built from the instance info's graph. ReturnOperator or ReleaseClaim ends the claim.
		 * Returns a null operator on a miss.
		 * InOutInstanceInfo: on a hit, gets the claimed operator's generation and sets bClaimed.
		 * Any thread.
		 */
		UE_API FOperatorAndInputs ClaimOperator(FOperatorPoolInstanceInfo& InOutInstanceInfo, const FOperatorContext& InContext);

		UE_API void AddOperator(const FOperatorPoolEntryID& InOperatorID, TUniquePtr<IOperator>&& InOperator, FInputVertexInterfaceData&& InputData, TSharedPtr<FGraphRenderCost>&& InRenderCost = {});
		UE_API void AddOperator(const FOperatorPoolEntryID& InOperatorID, FOperatorAndInputs&& OperatorAndInputs);

		/** Pools the operator and ends the instance info's claim, if it has one. Destroys the operator instead if its graph was invalidated after the instance info's generation. Any thread. */
		UE_API void ReturnOperator(const FOperatorPoolInstanceInfo& InInstanceInfo, FOperatorAndInputs&& OperatorAndInputs);

		/** Ends the instance info's claim without returning its operator. Any thread. */
		UE_API void ReleaseClaim(const FOperatorPoolInstanceInfo& InInstanceInfo);

		UE_API void BuildAndAddOperator(TUniquePtr<FOperatorBuildData> InBuildData);

		UE_API void TouchOperators(const FOperatorPoolEntryID& InOperatorID, int32 NumToTouch = 1);
		UE_API void TouchOperatorsViaAssetClassID(const FGuid& InAssetClassID, int32 NumToTouch = 1);

		UE_API bool IsStopping() const;

		/** Removes the entry's pooled operators before returning. Builds still in flight for it are destroyed when they finish. Any thread. */
		UE_API void RemoveOperatorsWithID(const FOperatorPoolEntryID& InOperatorID);
		UE_API void RemoveOperatorsWithAssetClassID(const FGuid& InAssetClassID);

		/**
		 * Removes the graph's operators for all operator settings. Pooled operators are removed before this returns.
		 * Claimed operators are destroyed when returned, and building operators when they finish.
		 * Any thread.
		 */
		UE_API void InvalidateGraph(const FGuid& InGraphInstanceID);

		/** Calls InvalidateGraph on each graph in the pool with an asset under InMountedAssetPath. Any thread. */
		UE_API void InvalidateGraphsInPath(const FString& InMountedAssetPath);

		/** Keeps up to InNumRetained pooled operators of the entry from eviction. 0 retains none. Any thread. */
		UE_API void SetRetainedCount(const FOperatorPoolEntryID& InOperatorID, int32 InNumRetained);

		UE_API int32 GetNumCachedOperatorsWithID(const FOperatorPoolEntryID& InOperatorID) const;

		/** Any thread. */
		UE_API FOperatorPoolEntryCounts GetEntryCounts(const FOperatorPoolEntryID& InOperatorID) const;

		UE_API int32 GetNumCachedOperatorsWithAssetClassID(const FGuid& InAssetClassID) const;

		/** au.MetaSound.Experimental.OperatorPool.SetMaxNumOperators overrides this while the cvar is 0 or more. */
		UE_API void SetMaxNumOperators(uint32 InMaxNumOperators);
#if METASOUND_OPERATORCACHEPROFILER_ENABLED
		UE_API void UpdateHitRateTracker();
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED

		UE_API void StopAsyncTasks();

		/** Stops async tasks and refuses new ones for the rest of the pool's life. Call from the game thread. */
		UE_API void Shutdown();

		using FTaskId = int32;
		using FTaskFunction = TUniqueFunction<void(FOperatorPool::FTaskId, TWeakPtr<FOperatorPool>)>;

	private:
		struct FPooledOperator
		{
			FOperatorAndInputs OperatorAndInputs;
			uint64 Generation = 0;

			/** Graph the operator was built from. A graph registered again under the same instance ID is a different graph. */
			TWeakPtr<const IGraph, ESPMode::ThreadSafe> Graph;
		};

		FTaskId LastTaskId = 0;

		UE_API void AddAssetIdToGraphIdLookUpInternal(const FGuid& InAssetClassID, const FOperatorPoolEntryID& InOperatorID);
		UE_API void AddOperatorInternal(const FOperatorPoolEntryID& InOperatorID, FOperatorAndInputs&& OperatorAndInputs);
		void AddOperatorInternal(const FOperatorPoolEntryID& InOperatorID, FPooledOperator&& InOperator);

		/** Returns false if the operator's graph was invalidated after its generation. The caller then destroys InOutOperator outside the lock. */
		bool AddOperatorLocked(const FOperatorPoolEntryID& InOperatorID, FPooledOperator& InOutOperator);
		bool IsInvalidatedLocked(const FOperatorPoolEntryID& InOperatorID, uint64 InGeneration) const;
		bool IsGraphInUseLocked(const FGuid& InGraphInstanceID) const;
		void ForgetGraphIfUnusedLocked(const FGuid& InGraphInstanceID);
		void RemoveLookUpsForEntryLocked(const FOperatorPoolEntryID& InOperatorID);
		void ReleaseClaimLocked(const FOperatorPoolEntryID& InOperatorID, uint64 InGeneration);
		void FinishBuildingLocked(const FOperatorPoolEntryID& InOperatorID, uint64 InGeneration, int32 InNumFinished);
		static uint64 AdvanceGeneration();
		uint32 GetMaxNumOperators() const;
		UE_API bool ExecuteTaskAsync(FTaskFunction&& InFunction);
		UE_API void Trim();

		FOperatorPoolSettings Settings;
		mutable FCriticalSection CriticalSection;

#if METASOUND_OPERATORCACHEPROFILER_ENABLED
		OperatorPoolPrivate::FWindowedHitRate HitRateTracker;
		TUniquePtr<Engine::FOperatorCacheStatTracker> CacheStatTracker;
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED

		// Notifies active build tasks to abort as soon as possible
		// and gates additional build tasks from being added.
		std::atomic<bool> bStopping;
		std::atomic<bool> bShutdown = false;

		TMap<FTaskId, UE::Tasks::FTask> ActiveBuildTasks;
		UE::Tasks::FPipe AsyncBuildPipe;

		TMap<FOperatorPoolEntryID, TArray<FPooledOperator>> Operators;
		TMap<FGuid, FOperatorPoolEntryID> AssetIdToGraphIdLookUp;
		TMultiMap<FOperatorPoolEntryID, FGuid> GraphIdToAssetIdLookUp;

		/** Generation of each claimed operator, per entry. */
		TMap<FOperatorPoolEntryID, TArray<uint64>> ClaimedGenerations;

		/** Generation of each operator still building, per entry. */
		TMap<FOperatorPoolEntryID, TArray<uint64>> BuildingGenerations;

		/** Generation of the latest InvalidateGraph per graph instance. Operators from an earlier generation are not pooled. */
		TMap<FGuid, uint64> GraphInvalidations;

		/** Generation of the latest RemoveOperatorsWithID per entry. Builds queued before the removal do not refill the entry. */
		TMap<FOperatorPoolEntryID, uint64> EntryInvalidations;

		/** Asset of each graph with operators pooled, claimed or building, for InvalidateGraphsInPath. */
		TMap<FGuid, FTopLevelAssetPath> GraphAssetPaths;

		/** Count of pooled operators per entry kept from LRU eviction. */
		TMap<FOperatorPoolEntryID, int32> RetainedCounts;

		TArray<FOperatorPoolEntryID> Stack;
	};
} // namespace Metasound




#undef UE_API
