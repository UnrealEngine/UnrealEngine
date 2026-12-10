// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundOperatorCache.h"

#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "MetasoundGeneratorModuleImpl.h"
#include "MetasoundGeneratorBuilder.h"
#include "MetasoundOperatorCacheStatTracker.h"
#include "MetasoundTrace.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Templates/UniquePtr.h"

namespace Metasound
{
	LLM_DEFINE_TAG(Audio_Metasound_OperatorPool);

#if METASOUND_OPERATORCACHEPROFILER_ENABLED
	TRACE_DECLARE_INT_COUNTER(MetaSound_OperatorPool_NumOperators, TEXT("MetaSound/OperatorPool/NumOperatorsInPool"));
	TRACE_DECLARE_FLOAT_COUNTER(MetaSound_OperatorPool_HitRatio, TEXT("MetaSound/OperatorPool/HitRatio"));
	TRACE_DECLARE_FLOAT_COUNTER(MetaSound_OperatorPool_WindowedHitRatio, TEXT("MetaSound/OperatorPool/WindowedHitRatio"));

	CSV_DEFINE_CATEGORY(MetaSound_OperatorPool, true);
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED

	namespace OperatorPoolPrivate
	{
		constexpr int32 DefaultSampleRateForDeprecatedAPI = 48000;
		constexpr float BlockRate = 100.f;

		static bool bMetasoundPoolSyncGraphRetrieval = true;
		FAutoConsoleVariableRef CVarMetasoundPoolSyncGraphRetrieval(
			TEXT("au.MetaSound.OperatorPoolSyncGraphRetrieval"),
			bMetasoundPoolSyncGraphRetrieval,
			TEXT("Retrieves graph on the requesting thread prior to asynchronous task to create instance.\n"),
			ECVF_Default);

		/** Shared by every pool. Starts at 1, so 0 can mean unset. */
		static std::atomic<uint64> InvalidationGeneration = 1;

		static int32 MaxNumOperatorsCVar = -1;
		FAutoConsoleVariableRef CVarMetaSoundExperimentalOperatorPoolSetMaxNumOperators(
			TEXT("au.MetaSound.Experimental.OperatorPool.SetMaxNumOperators"),
			MaxNumOperatorsCVar,
			TEXT("Set the maximum number of operators in each MetaSound operator pool. -1 leaves each pool's own limit; negative values are otherwise ignored. Applies the next time a pool adds an operator."),
			ECVF_Default);

		// TODO: Move this into the OperatorCacheStatTracker.
#if METASOUND_OPERATORCACHEPROFILER_ENABLED
		static std::atomic<uint32> CacheHitCount = 0;
		static std::atomic<uint32> CacheAttemptCount = 0;

		static float MetasoundPoolHitRateWindowSecondsCVar = 1.0f;
		FAutoConsoleVariableRef CVarMetasoundPoolHitRateWindowSeconds(
			TEXT("au.MetaSound.OperatorPoolHitRateWindowSeconds"),
			MetasoundPoolHitRateWindowSecondsCVar,
			TEXT("Control how long hit/miss results matter for the success rate reporting.\n"),
			ECVF_Default);

		double GetHitRatio()
		{
			uint32 NumHits = CacheHitCount;
			uint32 Total = CacheAttemptCount;
			if (Total > 0)
			{
				return static_cast<double>(NumHits) / static_cast<double>(Total);
			}
			else
			{
				return 0.f;
			}
		}

		FWindowedHitRate::FWindowedHitRate()
		: CurrTTLSeconds(MetasoundPoolHitRateWindowSecondsCVar)
		{
		}

		void FWindowedHitRate::Update()
		{
			if (bIsFirstUpdate)
			{
				bIsFirstUpdate = false;
				FirstUpdate();
			}

			if (CurrTTLSeconds != MetasoundPoolHitRateWindowSecondsCVar)
			{
				SetWindowLength(MetasoundPoolHitRateWindowSecondsCVar);
			}
	
			// Incorporate latest results
			// note:	there a sliver of a race condition here between the 2 values
			// 			but we should be able to afford the occasional off-by-one and
			// 			avoid mutex contention
			IntermediateResult Result( { CurrHitCount, CurrTotal });
			CurrHitCount = 0;
			CurrTotal = 0;
			RunningHitCount += Result.NumHits;
			RunningTotal += Result.Total;
			Result.TTLSeconds = CurrTTLSeconds;
			History.Emplace(MoveTemp(Result));
	
			// calculate delta time, update time
			const uint64 CurrentTimeCycles = FPlatformTime::Cycles64();
			const float DeltaTimeSeconds = FPlatformTime::ToSeconds64(CurrentTimeCycles - PreviousTimeCycles);
			PreviousTimeCycles = CurrentTimeCycles;
	
			// tick down intermediate results, remove any which have expired
			TickResults(DeltaTimeSeconds);
			
			if (RunningTotal > 0)
			{
				const float HitRatio = RunningHitCount / static_cast<float>(RunningTotal);
				TRACE_COUNTER_SET(MetaSound_OperatorPool_WindowedHitRatio, HitRatio);

				CSV_CUSTOM_STAT(MetaSound_OperatorPool, WindowedCacheHitRatio, HitRatio, ECsvCustomStatOp::Set);
			}
		}

		void FWindowedHitRate::AddHit()
		{
			++CurrHitCount;
			++CurrTotal;
		}
	
		void FWindowedHitRate::AddMiss()
		{
			++CurrTotal;
		}
	
		void FWindowedHitRate::SetWindowLength(const float InNewLengthSeconds)
		{
			if (!ensure(InNewLengthSeconds))
			{
				return;
			}
	
			const float Delta = InNewLengthSeconds - CurrTTLSeconds;
			CurrTTLSeconds = InNewLengthSeconds;
	
			// Delta is positive if the new length is longer than the old length.
			// perform an "inverse" Tick to adjust the TTLs in the History
			TickResults(-Delta);
		}
	
		void FWindowedHitRate::FirstUpdate()
		{
			PreviousTimeCycles = FPlatformTime::Cycles64();
		}
	
		void FWindowedHitRate::ExpireResult(const IntermediateResult& InResultToExpire)
		{	
			RunningHitCount -= InResultToExpire.NumHits;
			RunningTotal -= InResultToExpire.Total;
		}
	
		void FWindowedHitRate::TickResults(const float DeltaTimeSeconds)
		{
			// tick down intermediate results, remove any which have expired
			const int32 NumEntries = History.Num();
			for (int i = NumEntries - 1; i >= 0; --i)
			{
				IntermediateResult& Result = History[i];
				Result.TTLSeconds -= DeltaTimeSeconds;
				if (Result.TTLSeconds < 0.f)
				{
					ExpireResult(Result);
					History.RemoveAtSwap(i); // note: Result ref is no longer valid!
				}
			}
		}
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED

#if CSV_PROFILER
		template <typename TValue>
		void RecordOperatorStat(const FTopLevelAssetPath& InAssetPath, int32 CategoryIndex, const TValue& Value, ECsvCustomStatOp StatOp)
		{
			// Transient MetaSound graphs are guaranteed to have unique names, whereas asset
			// packages may have the same name but are guaranteed to have different package names.
			if (const UPackage* TransientPackage = GetTransientPackage())
			{
				if (InAssetPath.GetPackageName() == TransientPackage->GetFName())
				{
					FCsvProfiler::Get()->RecordCustomStat(InAssetPath.GetAssetName(), CategoryIndex, Value, StatOp);
					return;
				}
			}

			FCsvProfiler::Get()->RecordCustomStat(InAssetPath.GetPackageName(), CategoryIndex, Value, StatOp);
		}
#endif // CSV_PROFILER
	} // namespace OperatorPoolPrivate

#if CSV_PROFILER
	namespace Engine
	{
		void RecordOperatorStat(const FTopLevelAssetPath& InAssetPath, int32 CategoryIndex, int32 Value, ECsvCustomStatOp StatOp)
		{
			OperatorPoolPrivate::RecordOperatorStat(InAssetPath, CategoryIndex, Value, StatOp);
		}

		void RecordOperatorStat(const FTopLevelAssetPath& InAssetPath, int32 CategoryIndex, float Value, ECsvCustomStatOp StatOp)
		{
			OperatorPoolPrivate::RecordOperatorStat(InAssetPath, CategoryIndex, Value, StatOp);
		}

		void RecordOperatorStat(const FTopLevelAssetPath& InAssetPath, int32 CategoryIndex, double Value, ECsvCustomStatOp StatOp)
		{
			OperatorPoolPrivate::RecordOperatorStat(InAssetPath, CategoryIndex, Value, StatOp);
		}
	} // namespace Engine
#endif // CSV_PROFILER

	FOperatorBuildData::FOperatorBuildData(
		  FGeneratorInitParams&& InInitParams
		, Frontend::FGraphRegistryKey InRegistryKey
		, FGuid InAssetClassID
		, int32 InNumInstances
		, bool bInTouchExisting
	)
	: InitParams(InInitParams)
	, RegistryKey(InRegistryKey)
	, AssetClassID(InAssetClassID)
	, NumInstances(InNumInstances)
	, bTouchExisting(bInTouchExisting)
	{
	}

	FOperatorContext FOperatorContext::FromInitParams(const FGeneratorInitParams& InParams)
	{
		return FOperatorContext
		{
			.GraphAssetPath = InParams.Graph ? InParams.Graph->GetAssetPath() : InParams.AssetPath,
			.AssetPath = InParams.AssetPath
		};
	}

	FOperatorPoolEntryID::FOperatorPoolEntryID(FGuid InOperatorID, FOperatorSettings InSettings)
	: OperatorID(MoveTemp(InOperatorID))
	, OperatorSettings(MoveTemp(InSettings))
	{
	}

	FString FOperatorPoolEntryID::ToString() const
	{
		return FString::Printf(TEXT("%s %s"), *OperatorID.ToString(), *OperatorSettings.ToString());
	}

	bool operator<(const FOperatorPoolEntryID& InLHS, const FOperatorPoolEntryID& InRHS)
	{
		if (InLHS.OperatorID < InRHS.OperatorID)
		{
			return true;
		}
		else if (InRHS.OperatorID < InLHS.OperatorID)
		{
			return false;
		}
		else 
		{
			return InLHS.OperatorSettings < InRHS.OperatorSettings;
		}
	}

	bool operator==(const FOperatorPoolEntryID& InLHS, const FOperatorPoolEntryID& InRHS)
	{
		return (InLHS.OperatorID == InRHS.OperatorID) && (InLHS.OperatorSettings == InRHS.OperatorSettings);
	}


	FOperatorPool::FOperatorPool(FOperatorPoolSettings InSettings)
	: Settings(MoveTemp(InSettings))
	, AsyncBuildPipe(UE_SOURCE_LOCATION)
	{
#if METASOUND_OPERATORCACHEPROFILER_ENABLED
		CacheStatTracker = MakeUnique<Engine::FOperatorCacheStatTracker>(Settings.DeviceId);
#endif
	}

	FOperatorPool::~FOperatorPool()
	{
		StopAsyncTasks();

		// A task removes itself from ActiveBuildTasks before the pipe counts it finished, and ~FPipe checks the
		// pipe is empty.
		if (ensureMsgf(!AsyncBuildPipe.IsInContext(), TEXT("An operator pool must not be destroyed by one of its own tasks.")))
		{
			AsyncBuildPipe.WaitUntilEmpty();
		}
	}

	uint64 FOperatorPool::GetGeneration()
	{
		return OperatorPoolPrivate::InvalidationGeneration.load();
	}

	uint64 FOperatorPool::AdvanceGeneration()
	{
		return OperatorPoolPrivate::InvalidationGeneration.fetch_add(1) + 1;
	}

	FOperatorAndInputs FOperatorPool::ClaimOperator(const FOperatorPoolEntryID& InOperatorID, const FOperatorContext& InContext)
	{
		FOperatorAndInputs OpAndInputs;

		if (!IsStopping())
		{
			FScopeLock Lock(&CriticalSection);

			bool bCacheHit = false;
			if (TArray<FPooledOperator>* OperatorsWithID = Operators.Find(InOperatorID))
			{
				if (OperatorsWithID->Num() > 0)
				{
					OpAndInputs = OperatorsWithID->Pop().OperatorAndInputs;
					Stack.RemoveAt(Stack.FindLast(InOperatorID));
#if METASOUND_OPERATORCACHEPROFILER_ENABLED
					OperatorPoolPrivate::CacheHitCount++;
					bCacheHit = true;
					TRACE_COUNTER_DECREMENT(MetaSound_OperatorPool_NumOperators);
#endif
				}
			}

#if METASOUND_OPERATORCACHEPROFILER_ENABLED
			bCacheHit ? HitRateTracker.AddHit() : HitRateTracker.AddMiss();
			OperatorPoolPrivate::CacheAttemptCount++;
			TRACE_COUNTER_SET(MetaSound_OperatorPool_HitRatio, OperatorPoolPrivate::GetHitRatio());
			CacheStatTracker->RecordCacheEvent(InOperatorID, bCacheHit, InContext);
#endif
			UE_LOGF(LogMetasoundGenerator, VeryVerbose, "Attempt to claim operator with ID %ls from operator pool resulted in %ls", *InOperatorID.ToString(), *::LexToString(bCacheHit));
		}

		return OpAndInputs;
	}

	FOperatorAndInputs FOperatorPool::ClaimOperator(FOperatorPoolInstanceInfo& InOutInstanceInfo, const FOperatorContext& InContext)
	{
		FOperatorAndInputs OpAndInputs;

		if (!IsStopping())
		{
			FScopeLock Lock(&CriticalSection);

			const FOperatorPoolEntryID& EntryID = InOutInstanceInfo.EntryID;
			bool bCacheHit = false;
			if (TArray<FPooledOperator>* OperatorsWithID = Operators.Find(EntryID))
			{
				// Re-registering a graph keeps its instance ID, so the entry can hold operators of another graph.
				const TSharedPtr<const IGraph, ESPMode::ThreadSafe> InstanceInfoGraph = InOutInstanceInfo.Graph.Pin();
				const int32 Index = OperatorsWithID->FindLastByPredicate([&InstanceInfoGraph](const FPooledOperator& InOperator)
				{
					return InOperator.Graph.HasSameObject(InstanceInfoGraph.Get());
				});

				if (Index != INDEX_NONE)
				{
					FPooledOperator PooledOperator = MoveTemp((*OperatorsWithID)[Index]);
					OperatorsWithID->RemoveAt(Index);
					OpAndInputs = MoveTemp(PooledOperator.OperatorAndInputs);
					InOutInstanceInfo.Generation = PooledOperator.Generation;
					InOutInstanceInfo.bClaimed = true;
					Stack.RemoveAt(Stack.FindLast(EntryID));
					ClaimedGenerations.FindOrAdd(EntryID).Add(PooledOperator.Generation);
					if (!InOutInstanceInfo.GraphAssetPath.IsNull())
					{
						GraphAssetPaths.Add(EntryID.GetGraphInstanceID(), InOutInstanceInfo.GraphAssetPath);
					}
					bCacheHit = true;
#if METASOUND_OPERATORCACHEPROFILER_ENABLED
					OperatorPoolPrivate::CacheHitCount++;
					TRACE_COUNTER_DECREMENT(MetaSound_OperatorPool_NumOperators);
#endif
				}
			}

#if METASOUND_OPERATORCACHEPROFILER_ENABLED
			bCacheHit ? HitRateTracker.AddHit() : HitRateTracker.AddMiss();
			OperatorPoolPrivate::CacheAttemptCount++;
			TRACE_COUNTER_SET(MetaSound_OperatorPool_HitRatio, OperatorPoolPrivate::GetHitRatio());
			CacheStatTracker->RecordCacheEvent(EntryID, bCacheHit, InContext);
#endif
			UE_LOGF(LogMetasoundGenerator, VeryVerbose, "Attempt to claim operator with ID %ls from operator pool resulted in %ls", *EntryID.ToString(), *::LexToString(bCacheHit));
		}

		return OpAndInputs;
	}

	void FOperatorPool::AddOperator(const FOperatorPoolEntryID& InOperatorID, TUniquePtr<IOperator>&& InOperator, FInputVertexInterfaceData&& InInputData, TSharedPtr<FGraphRenderCost>&& InRenderCost)
	{
		AddOperator(InOperatorID, { MoveTemp(InOperator), MoveTemp(InInputData), MoveTemp(InRenderCost) });
	}

	void FOperatorPool::AddOperator(const FOperatorPoolEntryID& InOperatorID, FOperatorAndInputs&& OperatorAndInputs)
	{
		check(OperatorAndInputs.Operator.IsValid());

		ExecuteTaskAsync([OperatorID = InOperatorID, PooledOperator = FPooledOperator{ MoveTemp(OperatorAndInputs), GetGeneration() }](FTaskId, TWeakPtr<FOperatorPool> WeakPoolPtr) mutable
		{
			if (TSharedPtr<FOperatorPool> Pool = WeakPoolPtr.Pin())
			{
				Pool->AddOperatorInternal(OperatorID, MoveTemp(PooledOperator));
			}
		});
	}

	bool FOperatorPool::ExecuteTaskAsync(FOperatorPool::FTaskFunction&& InFunction)
	{
		using namespace UE::Tasks;

		if (IsStopping())
		{
			return false;
		}

		FTaskId TaskId = 0;
		{
			FScopeLock Lock(&CriticalSection);
			TaskId = ++LastTaskId;
		}

		// The task waits on the gate, so it can't finish and untrack itself before it is tracked.
		FTaskEvent LaunchGate{ UE_SOURCE_LOCATION };
		TSharedRef<std::atomic<bool>> bRefused = MakeShared<std::atomic<bool>>(false);
		TWeakPtr<FOperatorPool> WeakOpPool = AsShared();
		FTask NewTask = AsyncBuildPipe.Launch(UE_SOURCE_LOCATION, [WeakOpPool, TaskId, bRefused, PoolFunction = MoveTemp(InFunction)]() mutable
		{
			if (!bRefused->load())
			{
				PoolFunction(TaskId, WeakOpPool);
			}

			if (TSharedPtr<FOperatorPool> ThisPool = WeakOpPool.Pin())
			{
				FScopeLock Lock(&ThisPool->CriticalSection);
				ThisPool->ActiveBuildTasks.Remove(TaskId);
			}
		}, LaunchGate);

		bool bTracked = false;
		{
			FScopeLock Lock(&CriticalSection);

			// StopAsyncTasks raises the flag before it takes the lock, so a task it would miss is refused here.
			if (!IsStopping())
			{
				ActiveBuildTasks.Add(TaskId, NewTask);
				bTracked = true;
			}
		}

		bRefused->store(!bTracked);
		LaunchGate.Trigger();
		return bTracked;
	}

	void FOperatorPool::ReturnOperator(const FOperatorPoolInstanceInfo& InInstanceInfo, FOperatorAndInputs&& OperatorAndInputs)
	{
		check(OperatorAndInputs.Operator.IsValid());

		const bool bQueued = ExecuteTaskAsync([InstanceInfo = InInstanceInfo, PooledOperator = FPooledOperator{ MoveTemp(OperatorAndInputs), InInstanceInfo.Generation, InInstanceInfo.Graph }](FTaskId, TWeakPtr<FOperatorPool> WeakPoolPtr) mutable
		{
			TSharedPtr<FOperatorPool> Pool = WeakPoolPtr.Pin();
			if (!Pool.IsValid())
			{
				return;
			}

			// One lock, so a reader never sees the operator as neither claimed nor pooled.
			{
				FScopeLock Lock(&Pool->CriticalSection);
				if (InstanceInfo.bClaimed)
				{
					Pool->ReleaseClaimLocked(InstanceInfo.EntryID, InstanceInfo.Generation);
				}

				if (Pool->AddOperatorLocked(InstanceInfo.EntryID, PooledOperator) && !InstanceInfo.GraphAssetPath.IsNull())
				{
					Pool->GraphAssetPaths.Add(InstanceInfo.EntryID.GetGraphInstanceID(), InstanceInfo.GraphAssetPath);
				}
				else
				{
					Pool->ForgetGraphIfUnusedLocked(InstanceInfo.EntryID.GetGraphInstanceID());
				}
			}

			// Destroy an invalidated operator and call Trim() outside the lock, after CritSec is released.
			PooledOperator = { };
			Pool->Trim();
		});

		if (!bQueued)
		{
			ReleaseClaim(InInstanceInfo);
		}
	}

	void FOperatorPool::ReleaseClaim(const FOperatorPoolInstanceInfo& InInstanceInfo)
	{
		if (InInstanceInfo.bClaimed)
		{
			FScopeLock Lock(&CriticalSection);
			ReleaseClaimLocked(InInstanceInfo.EntryID, InInstanceInfo.Generation);
			ForgetGraphIfUnusedLocked(InInstanceInfo.EntryID.GetGraphInstanceID());
		}
	}

	void FOperatorPool::AddOperatorInternal(const FOperatorPoolEntryID& InOperatorID, FOperatorAndInputs&& OperatorAndInputs)
	{
		AddOperatorInternal(InOperatorID, FPooledOperator{ MoveTemp(OperatorAndInputs), GetGeneration() });
	}

	void FOperatorPool::AddOperatorInternal(const FOperatorPoolEntryID& InOperatorID, FPooledOperator&& InOperator)
	{
		if (!InOperator.OperatorAndInputs.Operator.IsValid())
		{
			return;
		}

		{
			FScopeLock Lock(&CriticalSection);
			AddOperatorLocked(InOperatorID, InOperator);
		}

		// Destroy a refused operator and call Trim() outside the lock, after CritSec is released
		// (see Trim() for deadlock details).
		// Note: another thread may claim the just-added operator between the
		// lock release and Trim(); Trim() re-reads Stack.Num() under its own
		// lock, so it will simply find nothing to trim in that case.
		InOperator = { };
		Trim();
	}

	bool FOperatorPool::AddOperatorLocked(const FOperatorPoolEntryID& InOperatorID, FPooledOperator& InOutOperator)
	{
		if (!InOutOperator.OperatorAndInputs.Operator.IsValid() || IsInvalidatedLocked(InOperatorID, InOutOperator.Generation))
		{
			return false;
		}

		Stack.Add(InOperatorID);
#if METASOUND_OPERATORCACHEPROFILER_ENABLED
		TRACE_COUNTER_INCREMENT(MetaSound_OperatorPool_NumOperators);
		CacheStatTracker->OnOperatorAdded(InOperatorID);
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED

		UE_LOGF(LogMetasoundGenerator, VeryVerbose, "Adding operator with ID %ls to operator pool", *InOperatorID.ToString());
		Operators.FindOrAdd(InOperatorID).Add(MoveTemp(InOutOperator));
		InOutOperator = { };
		return true;
	}

	bool FOperatorPool::IsInvalidatedLocked(const FOperatorPoolEntryID& InOperatorID, uint64 InGeneration) const
	{
		const uint64* GraphGeneration = GraphInvalidations.Find(InOperatorID.GetGraphInstanceID());
		const uint64* EntryGeneration = EntryInvalidations.Find(InOperatorID);
		return (GraphGeneration && InGeneration < *GraphGeneration) || (EntryGeneration && InGeneration < *EntryGeneration);
	}

	bool FOperatorPool::IsGraphInUseLocked(const FGuid& InGraphInstanceID) const
	{
		for (const TPair<FOperatorPoolEntryID, TArray<FPooledOperator>>& Pair : Operators)
		{
			if (Pair.Key.GetGraphInstanceID() == InGraphInstanceID && !Pair.Value.IsEmpty())
			{
				return true;
			}
		}

		const auto HasGraph = [&InGraphInstanceID](const TMap<FOperatorPoolEntryID, TArray<uint64>>& InMap)
		{
			for (const TPair<FOperatorPoolEntryID, TArray<uint64>>& Pair : InMap)
			{
				if (Pair.Key.GetGraphInstanceID() == InGraphInstanceID)
				{
					return true;
				}
			}
			return false;
		};
		return HasGraph(ClaimedGenerations) || HasGraph(BuildingGenerations);
	}

	void FOperatorPool::ForgetGraphIfUnusedLocked(const FGuid& InGraphInstanceID)
	{
		if (!IsGraphInUseLocked(InGraphInstanceID))
		{
			GraphAssetPaths.Remove(InGraphInstanceID);
		}
	}

	void FOperatorPool::RemoveLookUpsForEntryLocked(const FOperatorPoolEntryID& InOperatorID)
	{
		TArray<FGuid> RelatedAssetIDs;
		GraphIdToAssetIdLookUp.MultiFind(InOperatorID, RelatedAssetIDs);
		for (const FGuid& AssetID : RelatedAssetIDs)
		{
			AssetIdToGraphIdLookUp.Remove(AssetID);
		}
		GraphIdToAssetIdLookUp.Remove(InOperatorID);
	}

	void FOperatorPool::ReleaseClaimLocked(const FOperatorPoolEntryID& InOperatorID, uint64 InGeneration)
	{
		if (TArray<uint64>* Claims = ClaimedGenerations.Find(InOperatorID))
		{
			Claims->RemoveSingleSwap(InGeneration);
			if (Claims->IsEmpty())
			{
				ClaimedGenerations.Remove(InOperatorID);
			}
		}
	}

	void FOperatorPool::FinishBuildingLocked(const FOperatorPoolEntryID& InOperatorID, uint64 InGeneration, int32 InNumFinished)
	{
		if (TArray<uint64>* Building = BuildingGenerations.Find(InOperatorID))
		{
			for (int32 Index = 0; Index < InNumFinished; ++Index)
			{
				Building->RemoveSingleSwap(InGeneration);
			}

			if (Building->IsEmpty())
			{
				BuildingGenerations.Remove(InOperatorID);
			}
		}
	}

	bool FOperatorPool::IsStopping() const
	{
		return bStopping.load() || bShutdown.load();
	}

	void FOperatorPool::Shutdown()
	{
		bShutdown.store(true);
		StopAsyncTasks();
	}

	void FOperatorPool::StopAsyncTasks()
	{
		using namespace UE::Tasks;

		bStopping.store(true);

		// Move tasks to local copy in crit section to allow for safe mutation
		// of ActiveBuildTasks from within tasks and avoid deadlocks with
		// mutation of other pool resources while canceling remaining tasks.
		TMap<FTaskId, FTask> TasksToCancel;
		{
			FScopeLock Lock(&CriticalSection);
			TasksToCancel = MoveTemp(ActiveBuildTasks);
			ActiveBuildTasks.Reset();
		}

		if (!TasksToCancel.IsEmpty())
		{
			UE_LOGF(LogMetasoundGenerator, Display, "Cancelling active MetaSound Cache Pool Operator build requests...");

			for (TPair<FTaskId, FTask>& Pair : TasksToCancel)
			{
				FTask& TaskToCancel = Pair.Value;
				if (!TaskToCancel.IsCompleted())
				{
					TaskToCancel.Wait();
				}
			}
		}

		bStopping.store(false);
	}

	void FOperatorPool::BuildAndAddOperator(TUniquePtr<FOperatorBuildData> InBuildData)
	{
		using namespace UE::Tasks;
		using namespace OperatorPoolPrivate;

		if (!ensure(InBuildData))
		{
			return;
		}

		// Read the generation before retrieving the graph. An invalidation during retrieval then marks the build as older.
		const uint64 Generation = GetGeneration();

		TSharedPtr<const Metasound::FGraph> Graph;
		const bool bSyncGraphRetrieval = bMetasoundPoolSyncGraphRetrieval;
		if (bSyncGraphRetrieval)
		{
			// get the metasound graph and add to init params (might wait for async registration to complete)
			Graph = FMetasoundFrontendRegistryContainer::Get()->GetGraph(InBuildData->RegistryKey);
			if (!Graph.IsValid())
			{
				UE_LOGF(LogMetasoundGenerator, Error, "Failed to retrieve graph '%ls' synchronously when attempting to BuildAndAddOperator to pool", *InBuildData->RegistryKey.ToString());
				return;
			}
		}

		// The graph's instance ID is its asset class ID, and the registry key's class name is that ID.
		TOptional<FOperatorPoolEntryID> BuildingEntryID;
		FGuid GraphInstanceID;
		if (FGuid::Parse(InBuildData->RegistryKey.NodeKey.ClassName.Name.ToString(), GraphInstanceID) && InBuildData->NumInstances > 0)
		{
			BuildingEntryID.Emplace(GraphInstanceID, InBuildData->InitParams.OperatorSettings);
			FScopeLock Lock(&CriticalSection);

			// Add the lookups before the build, so RemoveOperatorsWithAssetClassID also finds this build.
			AssetIdToGraphIdLookUp.Add(InBuildData->AssetClassID, BuildingEntryID.GetValue());
			GraphIdToAssetIdLookUp.AddUnique(BuildingEntryID.GetValue(), InBuildData->AssetClassID);
			TArray<uint64>& Building = BuildingGenerations.FindOrAdd(BuildingEntryID.GetValue());
			for (int32 Index = 0; Index < InBuildData->NumInstances; ++Index)
			{
				Building.Add(Generation);
			}

			if (Graph.IsValid())
			{
				GraphAssetPaths.Add(GraphInstanceID, Graph->GetAssetPath());
			}
		}

		// Build operations should never keep the operator pool alive as this can delay app shutdown arbitrarily.
		const bool bQueued = ExecuteTaskAsync([Graph, bSyncGraphRetrieval, Generation, BuildingEntryID, PreCacheData = MoveTemp(InBuildData)](FTaskId, TWeakPtr<FOperatorPool> WeakPoolPtr)
		{
			using namespace OperatorPoolPrivate;

			LLM_SCOPE_BYTAG(Audio_Metasound_OperatorPool);
			METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE(Metasound::FOperatorPool::AsyncOperatorPrecache)

			if (!ensure(PreCacheData))
			{
				return;
			}

			// On every exit, stop counting the instances this task has not built.
			int32 NumStillBuilding = BuildingEntryID.IsSet() ? PreCacheData->NumInstances : 0;
			ON_SCOPE_EXIT
			{
				if (NumStillBuilding > 0)
				{
					if (TSharedPtr<FOperatorPool> OperatorPool = WeakPoolPtr.Pin())
					{
						FScopeLock Lock(&OperatorPool->CriticalSection);
						OperatorPool->FinishBuildingLocked(BuildingEntryID.GetValue(), Generation, NumStillBuilding);
					}
				}
			};

			if (Graph.IsValid())
			{
				PreCacheData->InitParams.Graph = Graph;
			}
			else if (!bSyncGraphRetrieval)
			{
				// get the metasound graph and add to init params (might wait for async registration to complete)
				PreCacheData->InitParams.Graph = FMetasoundFrontendRegistryContainer::Get()->GetGraph(PreCacheData->RegistryKey);
			}

			if (!PreCacheData->InitParams.Graph)
			{
				UE_LOGF(LogMetasoundGenerator, Error, "Failed to retrieve graph '%ls' async when attempting to BuildAndAddOperator to pool", *PreCacheData->RegistryKey.ToString());
				return;
			}

			int32 NumToBuild = PreCacheData->NumInstances;
			const FOperatorPoolEntryID EntryID{PreCacheData->InitParams.Graph->GetInstanceID(), PreCacheData->InitParams.OperatorSettings};

			if (PreCacheData->bTouchExisting)
			{
				TSharedPtr<FOperatorPool> OperatorPool = WeakPoolPtr.Pin();
				if (OperatorPool.IsValid())
				{
					// Get the number of instances already in the cache & move pre-existing to the top of the cache
					const int32 NumInCache = OperatorPool->GetNumCachedOperatorsWithID(EntryID);
					OperatorPool->TouchOperators(EntryID, FMath::Min(NumInCache, NumToBuild));
					NumToBuild -= NumInCache;
				}
			}

#if METASOUND_OPERATORCACHEPROFILER_ENABLED
			if (TSharedPtr<FOperatorPool> OperatorPool = WeakPoolPtr.Pin();
				OperatorPool.IsValid())
			{
				const int32 NumInCache = OperatorPool->GetNumCachedOperatorsWithID(EntryID);
				OperatorPool->CacheStatTracker->RecordPreCacheRequest(*PreCacheData, NumToBuild, NumInCache);
			}
#endif // METASOUND_OPERATORCACHEPROFILER_ENABLED

			for (int32 i = 0; i < NumToBuild; ++i)
			{
				// These build operations can take a fair bit of time, so
				// check continually for the validity of the operator pool
				// on each build request to abort if necessary if cancellation
				// is requested.
				TSharedPtr<FOperatorPool> OperatorPool = WeakPoolPtr.Pin();
				if (!OperatorPool.IsValid() || OperatorPool->IsStopping())
				{
					return;
				}

				FBuildResults BuildResults;
				// First operator to add will use the given graph render cost if set,
				// but subsequent ones must be recreated so they aren't shared between multiple instances
				if (i != 0 || !PreCacheData->InitParams.GraphRenderCost)
				{
					PreCacheData->InitParams.GraphRenderCost = FGraphRenderCost::MakeGraphRenderCost();
				}

				FPooledOperator PooledOperator{ GeneratorBuilder::BuildGraphOperator(PreCacheData->InitParams.OperatorSettings, PreCacheData->InitParams, BuildResults), Generation, PreCacheData->InitParams.Graph };
				GeneratorBuilder::LogBuildErrors(PreCacheData->InitParams.AssetPath, BuildResults);

				// One lock, so a reader never sees the operator as neither building nor pooled.
				{
					FScopeLock Lock(&OperatorPool->CriticalSection);
					if (NumStillBuilding > 0)
					{
						OperatorPool->FinishBuildingLocked(BuildingEntryID.GetValue(), Generation, 1);
						--NumStillBuilding;
					}

					// AddOperatorLocked refuses a build after its entry's removal or its graph's invalidation. A refused build does not restore the asset's lookup.
					if (OperatorPool->AddOperatorLocked(EntryID, PooledOperator))
					{
						OperatorPool->AddAssetIdToGraphIdLookUpInternal(PreCacheData->AssetClassID, EntryID);
						OperatorPool->GraphAssetPaths.Add(EntryID.GetGraphInstanceID(), PreCacheData->InitParams.Graph->GetAssetPath());
					}
					else
					{
						OperatorPool->ForgetGraphIfUnusedLocked(EntryID.GetGraphInstanceID());
					}
				}

				PooledOperator = { };
				OperatorPool->Trim();
			}
		});

		if (!bQueued && BuildingEntryID.IsSet())
		{
			FScopeLock Lock(&CriticalSection);
			FinishBuildingLocked(BuildingEntryID.GetValue(), Generation, BuildingGenerations.FindRef(BuildingEntryID.GetValue()).Num());
			ForgetGraphIfUnusedLocked(BuildingEntryID->GetGraphInstanceID());
		}
	}

	void FOperatorPool::TouchOperators(const FOperatorPoolEntryID& InOperatorID, int32 NumToTouch)
	{
		if (!IsStopping())
		{
			FScopeLock Lock(&CriticalSection);


			const int32 NumToMove = FMath::Min(NumToTouch, GetNumCachedOperatorsWithID(InOperatorID));
			UE_LOGF(LogMetasoundGenerator, VeryVerbose, "Touching operator %d operators with ID %ls in operator pool", NumToMove, *InOperatorID.ToString());
			if (!NumToMove)
			{
				return;
			}

			// add to the "top" (end)
			for (int32 i = 0; i < NumToMove; ++i)
			{
				Stack.Add(InOperatorID);
			}

			// remove from the "bottom" (beginning)
			for (int32 i = 0; i < NumToMove; ++i)
			{
				Stack.RemoveSingle(InOperatorID);
			}
		}
	}

	void FOperatorPool::TouchOperatorsViaAssetClassID(const FGuid& InAssetClassID, int32 NumToTouch)
	{
		if (!IsStopping())
		{
			FScopeLock Lock(&CriticalSection);
			FOperatorPoolEntryID* GraphIdPtr = AssetIdToGraphIdLookUp.Find(InAssetClassID);
			if (GraphIdPtr)
			{
				TouchOperators(*GraphIdPtr, NumToTouch);
			}
		}
	}

	void FOperatorPool::RemoveOperatorsWithID(const FOperatorPoolEntryID& InOperatorID)
	{
		if (IsStopping())
		{
			return;
		}

		UE_LOGF(LogMetasoundGenerator, VeryVerbose, "Removing operators with ID %ls from operator pool", *InOperatorID.ToString());

		// Take the operators out under the lock, so the pooled count is right when this returns. Destroy them on the pipe, never under CritSec.
		// Some operator dtors, such as ~FEnvelopeFollowerGenerator, call OnAudioDeviceDestroyed.Remove() and take the delegate's write lock.
		TArray<FPooledOperator> OperatorsToDestroy;
		{
			FScopeLock Lock(&CriticalSection);

			// Builds already queued for the entry are destroyed when they finish. They stop counting as building.
			if (BuildingGenerations.Contains(InOperatorID) || EntryInvalidations.Contains(InOperatorID))
			{
				EntryInvalidations.Add(InOperatorID, AdvanceGeneration());
			}

			Operators.RemoveAndCopyValue(InOperatorID, OperatorsToDestroy);
			const int32 NumRemoved = Stack.Remove(InOperatorID);
			ForgetGraphIfUnusedLocked(InOperatorID.GetGraphInstanceID());

#if METASOUND_OPERATORCACHEPROFILER_ENABLED
			TRACE_COUNTER_SUBTRACT(MetaSound_OperatorPool_NumOperators, int64(NumRemoved));
			CacheStatTracker->OnOperatorRemoved(InOperatorID);
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED
		}

		if (!OperatorsToDestroy.IsEmpty())
		{
			ExecuteTaskAsync([OperatorsToDestroy = MoveTemp(OperatorsToDestroy)](FTaskId, TWeakPtr<FOperatorPool>) mutable
			{
				OperatorsToDestroy.Empty();
			});
		}
	}

	void FOperatorPool::RemoveOperatorsWithAssetClassID(const FGuid& InAssetClassID)
	{
		TOptional<FOperatorPoolEntryID> EntryToRemove;
		{
			FScopeLock Lock(&CriticalSection);
			const FOperatorPoolEntryID* GraphIdPtr = AssetIdToGraphIdLookUp.Find(InAssetClassID);
			if (GraphIdPtr)
			{
				const FOperatorPoolEntryID GraphId = *GraphIdPtr;
				if (GraphIdToAssetIdLookUp.Num(GraphId) <= 1)
				{
					// Only remove operators if there are no other assets pointing to the same operator
					EntryToRemove = GraphId;
				}

				GraphIdToAssetIdLookUp.Remove(GraphId, InAssetClassID);
				AssetIdToGraphIdLookUp.Remove(InAssetClassID);
			}
		}

		// Call outside the lock, so no task launches while CritSec is held.
		if (EntryToRemove.IsSet())
		{
			RemoveOperatorsWithID(EntryToRemove.GetValue());
		}
	}

	void FOperatorPool::InvalidateGraph(const FGuid& InGraphInstanceID)
	{
		if (IsStopping() || !InGraphInstanceID.IsValid())
		{
			return;
		}

		// Take the operators out now, so no voice claims one after this returns. Destroy them on the pipe.
		TArray<FPooledOperator> OperatorsToDestroy;
		{
			FScopeLock Lock(&CriticalSection);

			// A graph with nothing pooled, claimed or building has no operator to invalidate.
			if (!IsGraphInUseLocked(InGraphInstanceID))
			{
				return;
			}

			GraphInvalidations.Add(InGraphInstanceID, AdvanceGeneration());

			for (TMap<FOperatorPoolEntryID, TArray<FPooledOperator>>::TIterator It = Operators.CreateIterator(); It; ++It)
			{
				if (It.Key().GetGraphInstanceID() != InGraphInstanceID)
				{
					continue;
				}

				const FOperatorPoolEntryID EntryID = It.Key();
				OperatorsToDestroy.Append(MoveTemp(It.Value()));
				Stack.Remove(EntryID);
				RemoveLookUpsForEntryLocked(EntryID);
				It.RemoveCurrent();

#if METASOUND_OPERATORCACHEPROFILER_ENABLED
				CacheStatTracker->OnOperatorRemoved(EntryID);
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED
			}

			ForgetGraphIfUnusedLocked(InGraphInstanceID);

#if METASOUND_OPERATORCACHEPROFILER_ENABLED
			TRACE_COUNTER_SUBTRACT(MetaSound_OperatorPool_NumOperators, int64(OperatorsToDestroy.Num()));
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED
		}

		if (!OperatorsToDestroy.IsEmpty())
		{
			UE_LOGF(LogMetasoundGenerator, Verbose, "Removed %d operators of invalidated graph %ls", OperatorsToDestroy.Num(), *InGraphInstanceID.ToString());
			ExecuteTaskAsync([OperatorsToDestroy = MoveTemp(OperatorsToDestroy)](FTaskId, TWeakPtr<FOperatorPool>) mutable
			{
				OperatorsToDestroy.Empty();
			});
		}
	}

	void FOperatorPool::InvalidateGraphsInPath(const FString& InMountedAssetPath)
	{
		if (InMountedAssetPath.IsEmpty())
		{
			return;
		}

		TArray<FGuid> GraphInstanceIDs;
		{
			FScopeLock Lock(&CriticalSection);
			for (const TPair<FGuid, FTopLevelAssetPath>& Pair : GraphAssetPaths)
			{
				if (Pair.Value.GetPackageName().ToString().StartsWith(InMountedAssetPath))
				{
					GraphInstanceIDs.Add(Pair.Key);
				}
			}
		}

		// Call outside the lock, so no task launches while CritSec is held.
		for (const FGuid& GraphInstanceID : GraphInstanceIDs)
		{
			InvalidateGraph(GraphInstanceID);
		}
	}

	void FOperatorPool::SetRetainedCount(const FOperatorPoolEntryID& InOperatorID, int32 InNumRetained)
	{
		bool bLowered = false;
		{
			FScopeLock Lock(&CriticalSection);
			bLowered = InNumRetained < RetainedCounts.FindRef(InOperatorID);
			if (InNumRetained > 0)
			{
				RetainedCounts.Add(InOperatorID, InNumRetained);
			}
			else
			{
				RetainedCounts.Remove(InOperatorID);
			}
		}

		// A lower count frees operators it kept over the pool's limit. Trim outside the lock, after CritSec is released.
		if (bLowered)
		{
			Trim();
		}
	}

	void FOperatorPool::SetMaxNumOperators(uint32 InMaxNumOperators)
	{
		if (!IsStopping())
		{
			{
				FScopeLock Lock(&CriticalSection);
				Settings.MaxNumOperators = InMaxNumOperators;
			}

			// Call Trim() outside the lock so any evicted operators are destroyed
			// after CritSec is released (see Trim() for deadlock details).
			Trim();
		}
	}

	uint32 FOperatorPool::GetMaxNumOperators() const
	{
		const int32 MaxNumOperatorsOverride = OperatorPoolPrivate::MaxNumOperatorsCVar;
		return MaxNumOperatorsOverride >= 0 ? static_cast<uint32>(MaxNumOperatorsOverride) : Settings.MaxNumOperators;
	}

	int32 FOperatorPool::GetNumCachedOperatorsWithID(const FOperatorPoolEntryID& InOperatorID) const
	{
		FScopeLock Lock(&CriticalSection);
		if (TArray<FPooledOperator> const* OperatorsWithID = Operators.Find(InOperatorID))
		{
			return OperatorsWithID->Num();
		}

		return 0;
	}

	FOperatorPoolEntryCounts FOperatorPool::GetEntryCounts(const FOperatorPoolEntryID& InOperatorID) const
	{
		FScopeLock Lock(&CriticalSection);

		const auto CountCurrent = [this, &InOperatorID](const TArray<uint64>* InGenerations)
		{
			int32 NumCurrent = 0;
			if (InGenerations)
			{
				for (const uint64 Generation : *InGenerations)
				{
					NumCurrent += IsInvalidatedLocked(InOperatorID, Generation) ? 0 : 1;
				}
			}
			return NumCurrent;
		};

		FOperatorPoolEntryCounts Counts;
		Counts.NumPooled = GetNumCachedOperatorsWithID(InOperatorID);
		Counts.NumClaimed = CountCurrent(ClaimedGenerations.Find(InOperatorID));
		Counts.NumBuilding = CountCurrent(BuildingGenerations.Find(InOperatorID));
		return Counts;
	}

	int32 FOperatorPool::GetNumCachedOperatorsWithAssetClassID(const FGuid& InAssetClassID) const
	{
		FScopeLock Lock(&CriticalSection);
		if (const FOperatorPoolEntryID* GraphIdPtr = AssetIdToGraphIdLookUp.Find(InAssetClassID))
		{
			return GetNumCachedOperatorsWithID(*GraphIdPtr);
		}

		return 0;
	}

	void FOperatorPool::AddAssetIdToGraphIdLookUpInternal(const FGuid& InAssetClassID, const FOperatorPoolEntryID& InOperatorID)
	{
		FScopeLock Lock(&CriticalSection);
		AssetIdToGraphIdLookUp.Add(InAssetClassID, InOperatorID);
		GraphIdToAssetIdLookUp.AddUnique(InOperatorID, InAssetClassID);
	}

#if METASOUND_OPERATORCACHEPROFILER_ENABLED
	void FOperatorPool::UpdateHitRateTracker()
	{
		HitRateTracker.Update();
	}
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED

	void FOperatorPool::Trim()
	{
		// Collect evicted operators outside the lock scope, then destroy them
		// after CritSec is released. Operator dtors (e.g.
		// FEnvelopeFollowerGenerator::~) call OnAudioDeviceDestroyed.Remove(),
		// which acquires the TS delegate write lock. Destroying under CritSec
		// while the broadcast thread holds the read lock can cause deadlock
		TArray<FPooledOperator> TrimmedOperators;
		{
			FScopeLock Lock(&CriticalSection);
			const int32 NumToTrim = Stack.Num() - static_cast<int32>(GetMaxNumOperators());
			if (NumToTrim > 0)
			{
				TrimmedOperators.Reserve(NumToTrim);
				TArray<int32> TrimmedStackIndices;
				TrimmedStackIndices.Reserve(NumToTrim);
				UE_LOGF(LogMetasoundGenerator, Verbose, "Trimming %d operators", NumToTrim);

				for (int32 StackIndex = 0; StackIndex < Stack.Num() && TrimmedOperators.Num() < NumToTrim; ++StackIndex)
				{
					const FOperatorPoolEntryID EntryID = Stack[StackIndex];
					TArray<FPooledOperator>* OperatorArray = Operators.Find(EntryID);
					if (!ensure(OperatorArray && OperatorArray->Num() > 0))
					{
						continue;
					}

					if (OperatorArray->Num() <= RetainedCounts.FindRef(EntryID))
					{
						continue;
					}

					UE_LOGF(LogMetasoundGenerator, VeryVerbose, "Trimming operator with ID %ls", *EntryID.ToString());
					TrimmedOperators.Add(OperatorArray->Pop(EAllowShrinking::No));
					TrimmedStackIndices.Add(StackIndex);

					if (OperatorArray->Num() == 0)
					{
						Operators.Remove(EntryID);
						// Remove related asset IDs
						TArray<FGuid> RelatedAssetIDs;
						GraphIdToAssetIdLookUp.MultiFind(EntryID, RelatedAssetIDs);

						for (const FGuid& AssetID : RelatedAssetIDs)
						{
							AssetIdToGraphIdLookUp.Remove(AssetID);
							GraphIdToAssetIdLookUp.Remove(EntryID, AssetID);
						}

						ForgetGraphIfUnusedLocked(EntryID.GetGraphInstanceID());
					}

#if METASOUND_OPERATORCACHEPROFILER_ENABLED
					CacheStatTracker->OnOperatorTrimmed(EntryID);
#endif // METASOUND_OPERATORCACHEPROFILER_ENABLED
				}

				for (int32 Index = TrimmedStackIndices.Num() - 1; Index >= 0; --Index)
				{
					Stack.RemoveAt(TrimmedStackIndices[Index], EAllowShrinking::No);
				}

				UE_CLOGF(TrimmedOperators.Num() < NumToTrim, LogMetasoundGenerator, Verbose, "Operator pool is %d over its limit: the rest of its operators are retained.", NumToTrim - TrimmedOperators.Num());
#if METASOUND_OPERATORCACHEPROFILER_ENABLED
				TRACE_COUNTER_SUBTRACT(MetaSound_OperatorPool_NumOperators, int64(TrimmedOperators.Num()));
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED
			}
		}
		// TrimmedOperators destructs here — CritSec is NOT held
	}
} // namespace Metasound
