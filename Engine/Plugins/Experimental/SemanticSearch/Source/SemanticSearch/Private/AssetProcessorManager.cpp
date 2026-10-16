// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetProcessorManager.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Async/Async.h"
#include "ISemanticSearchModule.h"
#include "Misc/ScopeRWLock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SemanticSearchDerivedDataBuilder.h"
#include "SemanticSearchModule.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

#include <atomic>

namespace UE::SemanticSearch
{
	using namespace UE::DerivedData;
	FAssetProcessorManager& FAssetProcessorManager::Get()
	{
		static FAssetProcessorManager ManagerSingleton;
		return ManagerSingleton;
	}

	FAssetProcessorManager::FAssetProcessorManager()
	{
		OnObjectsReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddRaw(this, &FAssetProcessorManager::OnObjectsReinstanced);
		OnModuleUnloadedHandle = FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.AddRaw(this, &FAssetProcessorManager::OnModuleUnloaded);
		OnHotReloadCompleteHandle = FCoreUObjectDelegates::ReloadReinstancingCompleteDelegate.AddRaw(this, &FAssetProcessorManager::OnHotReloadComplete);
	}

	FAssetProcessorManager::~FAssetProcessorManager()
	{
		FCoreUObjectDelegates::OnObjectsReinstanced.Remove(OnObjectsReinstancedHandle);
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Remove(OnModuleUnloadedHandle);
		FCoreUObjectDelegates::ReloadReinstancingCompleteDelegate.Remove(OnHotReloadCompleteHandle);
	}

	TSharedPtr<IAssetProcessor> FAssetProcessorManager::GetProcessorForAsset(const FAssetData& InAssetData) const
	{
		FReadScopeLock ReadLock(AssetTypeToProcessorLock);
		if (const TSharedPtr<IAssetProcessor>* Ptr = AssetTypeToProcessor.Find(InAssetData.AssetClassPath))
		{
			return *Ptr;
		}
		return nullptr;
	}

	TSet<FName> FAssetProcessorManager::GetSupportedClassNames() const
	{
		FReadScopeLock ReadLock(AssetTypeToProcessorLock);
		TSet<FName> Out;
		Out.Reserve(AssetTypeToProcessor.Num());
		for (const TPair<FTopLevelAssetPath, TSharedPtr<IAssetProcessor>>& Pair : AssetTypeToProcessor)
		{
			if (Pair.Value)
			{
				Out.Add(Pair.Key.GetAssetName());
			}
		}
		return Out;
	}

	TArray<TPair<UClass*, bool>> FAssetProcessorManager::GetSupportedRootClasses() const
	{
		TArray<TPair<UClass*, bool>> Out;
		FReadScopeLock ReadLock(AssetTypeToProcessorLock);
		Out.Reserve(AssetTypeToProcessor.Num());
		for (const TPair<FTopLevelAssetPath, TSharedPtr<IAssetProcessor>>& Pair : AssetTypeToProcessor)
		{
			if (!Pair.Value)
			{
				continue;
			}

			// Derived-class entries share the root's processor but are keyed by the subclass path;
			// only entries keyed by the processor's own supported class are root registrations.
			UClass& RootClass = Pair.Value->GetSupportedClass();
			if (RootClass.GetClassPathName() != Pair.Key)
			{
				continue;
			}

			Out.Emplace(&RootClass, Pair.Value->SupportDerivedClasses());
		}
		return Out;
	}

	void FAssetProcessorManager::GetSupportedAssetCountAsync(TUniqueFunction<void(int32)>&& OnComplete) const
	{
		AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,
			[this, OnComplete = MoveTemp(OnComplete)]() mutable
			{
				const int32 Count = ComputeSupportedAssetCount();
				AsyncTask(ENamedThreads::GameThread, [Count, OnComplete = MoveTemp(OnComplete)]() mutable
				{
					OnComplete(Count);
				});
			});
	}

	void FAssetProcessorManager::ClearBuildCache()
	{
		BuildsJobs.Empty();
	}

	void FAssetProcessorManager::SetSlowPathMode(ESlowPathMode InMode)
	{
		SlowPathMode = InMode;
	}

	ESlowPathMode FAssetProcessorManager::GetSlowPathMode() const
	{
		return SlowPathMode;
	}

	FARFilter FAssetProcessorManager::MakeSupportedAssetFilter() const
	{
		FARFilter Filter;

		// Collect all unique class paths that have a processor entry.
		// Derived classes are pre-populated by PopulateChildClassesCache.
		{
			FReadScopeLock ReadLock(AssetTypeToProcessorLock);
			Filter.ClassPaths.Reserve(AssetTypeToProcessor.Num());
			for (const auto& Pair : AssetTypeToProcessor)
			{
				if (Pair.Value)
				{
					Filter.ClassPaths.Add(Pair.Key);
				}
			}
		}

		Filter.bRecursiveClasses = false;
		// Must stay true: enumerating with this filter off the game thread otherwise takes the
		// in-memory path, which asserts. Unsaved assets are excluded as a result, which is correct
		// here anyway — GenerateAssetHash cannot key an asset with no saved package data.
		Filter.bIncludeOnlyOnDiskAssets = true;
		return Filter;
	}

	int32 FAssetProcessorManager::ComputeSupportedAssetCount() const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SemanticSearch::ComputeSupportedAssetCount);

		const FARFilter Filter = MakeSupportedAssetFilter();
		if (Filter.ClassPaths.IsEmpty())
		{
			return 0;
		}

		int32 Total = 0;
		IAssetRegistry::GetChecked().EnumerateAssets(Filter,
			[&Total](const FAssetData& Asset)
			{
				if (!Asset.IsRedirector() && ISemanticSearchModule::IsInIndexedFolder(Asset))
				{
					++Total;
				}
				return true;
			});

		return Total;
	}

	void FAssetProcessorManager::CancelAllTasks()
	{
		BuildsJobs.ForEach([](auto& Pair) { Pair.Value->KeepAlive(); });
		BuildsJobs.ForEach([](auto& Pair) { Pair.Value->Cancel(); });
		BuildsJobs.ForEach([](auto& Pair) { Pair.Value->Wait(); });
		BuildsJobs.Empty();
	}

	bool FAssetProcessorManager::GetOrCreateTask(const FAssetData& InAssetData, TFunctionRef<void(const TSharedRef<Private::FSemanticSearchBuildCacheTask>&)> InApply)
	{
		if (!ISemanticSearchModule::IsEnabled())
		{
			UE_LOGF(LogSemanticSearch, Warning, "Indexing data request rejected: semantic search is disabled.");
			return false;
		}

		TSharedPtr<IAssetProcessor> AssetProcessor = GetProcessorForAsset(InAssetData);
		if (!AssetProcessor)
		{
			return false;
		}

		FCacheKey CacheKey = Private::FSemanticSearchBuildCacheTask::GenerateCacheKey(InAssetData, AssetProcessor.ToSharedRef());
		if (CacheKey == FCacheKey::Empty)
		{
			return false;
		}

		BuildsJobs.FindOrProduceAndApply(
			CacheKey,
			[&InAssetData, &AssetProcessor, &CacheKey]() -> TSharedRef<Private::FSemanticSearchBuildCacheTask>
			{
				return Private::FSemanticSearchBuildCacheTask::Create(InAssetData, AssetProcessor.ToSharedRef(), MoveTemp(CacheKey)).ToSharedRef();
			},
			InApply);

		return true;
	}

	bool FAssetProcessorManager::GetCaptionData(const FAssetData& InAssetData, TUniqueFunction<void(FAssetCaptionResult&&, FString&&, EAssetIndexFailureReason)>&& InOnDataAvailable)
	{
		return GetOrCreateTask(InAssetData, [&InOnDataAvailable](const TSharedRef<Private::FSemanticSearchBuildCacheTask>& Task)
		{
			Task->GetCaptionData([OnDataAvailable = MoveTemp(InOnDataAvailable)](Private::FCaptionDerivedData&& CaptionData, FString&& ErrorMessage, EAssetIndexFailureReason Reason) mutable
			{
				FAssetCaptionResult Result;
				Result.Caption   = MoveTemp(CaptionData.Caption);
				Result.Keywords  = MoveTemp(CaptionData.Keywords);
				OnDataAvailable(MoveTemp(Result), MoveTemp(ErrorMessage), Reason);
			});
		});
	}

	bool FAssetProcessorManager::GetQuantizedEmbeddingData(const FAssetData& InAssetData, const FIoHash& CodebookHash,
		TUniqueFunction<void(FAssetQuantizedEmbeddingResult&&, FString&&, EAssetIndexFailureReason)>&& InOnDataAvailable, bool bBuildOnMiss)
	{
		return GetOrCreateTask(InAssetData, [&InOnDataAvailable, &CodebookHash, bBuildOnMiss](const TSharedRef<Private::FSemanticSearchBuildCacheTask>& Task)
		{
			Task->GetQuantizedEmbeddingData(CodebookHash,
				[OnDataAvailable = MoveTemp(InOnDataAvailable)](Private::FQuantizedEmbeddingDerivedData&& QuantizedData, FString&& ErrorMessage, EAssetIndexFailureReason Reason) mutable
				{
					FAssetQuantizedEmbeddingResult Result;
					Result.QuantizedCodes = MoveTemp(QuantizedData.QuantizedEmbedding);
					OnDataAvailable(MoveTemp(Result), MoveTemp(ErrorMessage), Reason);
				}, bBuildOnMiss);
		});
	}

	bool FAssetProcessorManager::GetEmbeddingData(const FAssetData& InAssetData, TUniqueFunction<void(FAssetEmbeddingResult&&, FString&&, EAssetIndexFailureReason)>&& InOnDataAvailable, bool bBuildOnMiss)
	{
		return GetOrCreateTask(InAssetData, [&InOnDataAvailable, bBuildOnMiss](const TSharedRef<Private::FSemanticSearchBuildCacheTask>& Task)
		{
			Task->GetEmbeddingData([OnDataAvailable = MoveTemp(InOnDataAvailable)](Private::FEmbeddingDerivedData&& EmbeddingData, FString&& ErrorMessage, EAssetIndexFailureReason Reason) mutable
			{
				FAssetEmbeddingResult Result;
				Result.Embedding = MoveTemp(EmbeddingData.Embedding);
				OnDataAvailable(MoveTemp(Result), MoveTemp(ErrorMessage), Reason);
			}, bBuildOnMiss);
		});
	}

	/**
	 * Shared completion tracker for combined indexing data fetches.
	 * Holds partial results from caption and embedding/quantized callbacks,
	 * fires the final callback when both have completed.
	 */
	struct FIndexingDataTracker
	{
		TUniqueFunction<void(FAssetIndexingResult&&, FString&&, EAssetIndexFailureReason)> Callback;
		FCriticalSection Lock;
		FAssetIndexingResult Result;
		FString Error;
		EAssetIndexFailureReason Reason = EAssetIndexFailureReason::None;
		std::atomic<int32> CompletedCount{0};

		explicit FIndexingDataTracker(TUniqueFunction<void(FAssetIndexingResult&&, FString&&, EAssetIndexFailureReason)>&& InCallback)
			: Callback(MoveTemp(InCallback)) {}

		void OnCaptionComplete(FAssetCaptionResult&& InCaption, FString&& InError, EAssetIndexFailureReason InReason)
		{
			{
				FScopeLock ScopeLock(&Lock);
				Result.Caption = MoveTemp(InCaption.Caption);
				Result.Keywords = MoveTemp(InCaption.Keywords);
				if (!InError.IsEmpty() && Error.IsEmpty()) { Error = MoveTemp(InError); Reason = InReason; }
			}
			TryFireCallback();
		}

		void OnEmbeddingComplete(FAssetEmbeddingResult&& InEmbedding, FString&& InError, EAssetIndexFailureReason InReason)
		{
			{
				FScopeLock ScopeLock(&Lock);
				Result.Embedding = MoveTemp(InEmbedding.Embedding);
				if (!InError.IsEmpty() && Error.IsEmpty()) { Error = MoveTemp(InError); Reason = InReason; }
			}
			TryFireCallback();
		}

		void OnQuantizedComplete(FAssetQuantizedEmbeddingResult&& InQuantized, FString&& InError, EAssetIndexFailureReason InReason)
		{
			{
				FScopeLock ScopeLock(&Lock);
				Result.QuantizedCodes = MoveTemp(InQuantized.QuantizedCodes);
				if (!InError.IsEmpty() && Error.IsEmpty()) { Error = MoveTemp(InError); Reason = InReason; }
			}
			TryFireCallback();
		}

	private:
		void TryFireCallback()
		{
			if (CompletedCount.fetch_add(1, std::memory_order_acq_rel) == 1)
			{
				Callback(MoveTemp(Result), MoveTemp(Error), Reason);
			}
		}
	};

	bool FAssetProcessorManager::GetIndexingData(const FAssetData& InAssetData,
		TUniqueFunction<void(FAssetIndexingResult&&, FString&&, EAssetIndexFailureReason)>&& InOnDataAvailable, bool bBuildOnMiss)
	{
		return GetOrCreateTask(InAssetData,
			[&InOnDataAvailable, bBuildOnMiss](const TSharedRef<Private::FSemanticSearchBuildCacheTask>& Task)
			{
				Task->GetRecordData(
					[OnDataAvailable = MoveTemp(InOnDataAvailable)](
						Private::FEmbeddingDerivedData&& EmbeddingData,
						Private::FCaptionDerivedData&& CaptionData,
						FString&& ErrorMessage,
						EAssetIndexFailureReason Reason) mutable
					{
						FAssetIndexingResult Result;
						Result.Caption = MoveTemp(CaptionData.Caption);
						Result.Keywords = MoveTemp(CaptionData.Keywords);
						Result.Embedding = MoveTemp(EmbeddingData.Embedding);
						OnDataAvailable(MoveTemp(Result), MoveTemp(ErrorMessage), Reason);
					}, bBuildOnMiss);
			});
	}

	bool FAssetProcessorManager::GetQuantizedIndexingData(const FAssetData& InAssetData, const FIoHash& CodebookHash,
		TUniqueFunction<void(FAssetIndexingResult&&, FString&&, EAssetIndexFailureReason)>&& InOnDataAvailable, bool bBuildOnMiss)
	{
		TSharedRef<FIndexingDataTracker> Tracker = MakeShared<FIndexingDataTracker>(MoveTemp(InOnDataAvailable));

		return GetOrCreateTask(InAssetData,
			[&Tracker, &CodebookHash, bBuildOnMiss](const TSharedRef<Private::FSemanticSearchBuildCacheTask>& Task)
			{
				Task->GetCaptionData(
					[Tracker](Private::FCaptionDerivedData&& CaptionData, FString&& ErrorMessage, EAssetIndexFailureReason Reason) mutable
					{
						FAssetCaptionResult Result;
						Result.Caption = MoveTemp(CaptionData.Caption);
						Result.Keywords = MoveTemp(CaptionData.Keywords);
						Tracker->OnCaptionComplete(MoveTemp(Result), MoveTemp(ErrorMessage), Reason);
					});

				Task->GetQuantizedEmbeddingData(CodebookHash,
					[Tracker](Private::FQuantizedEmbeddingDerivedData&& QuantizedData, FString&& ErrorMessage, EAssetIndexFailureReason Reason) mutable
					{
						FAssetQuantizedEmbeddingResult Result;
						Result.QuantizedCodes = MoveTemp(QuantizedData.QuantizedEmbedding);
						Tracker->OnQuantizedComplete(MoveTemp(Result), MoveTemp(ErrorMessage), Reason);
					}, bBuildOnMiss);
			});
	}

	void FAssetProcessorManager::BatchGetIndexingData(
		TConstArrayView<FAssetData> Assets,
		TFunction<void(const FAssetData& Asset, FAssetIndexingResult&&, FString&&, EAssetIndexFailureReason)> OnAssetResult,
		bool bBuildOnMiss)
	{
		if (!ISemanticSearchModule::IsEnabled())
		{
			for (const FAssetData& Asset : Assets)
			{
				OnAssetResult(Asset, {}, FString(TEXT("Semantic search is disabled.")), EAssetIndexFailureReason::None);
			}
			return;
		}

		using namespace DerivedData;

		TArray<Private::FBatchDDCEntry> Entries;
		Entries.Reserve(Assets.Num());

		for (const FAssetData& Asset : Assets)
		{
			TSharedPtr<IAssetProcessor> Processor = GetProcessorForAsset(Asset);
			if (!Processor)
			{
				OnAssetResult(Asset, FAssetIndexingResult(), FString(TEXT("No processor")), EAssetIndexFailureReason::None);
				continue;
			}

			FCacheKey CacheKey = Private::FSemanticSearchBuildCacheTask::GenerateCacheKey(Asset, Processor.ToSharedRef());
			if (CacheKey == FCacheKey::Empty)
			{
				OnAssetResult(Asset, FAssetIndexingResult(), FString(TEXT("Invalid cache key")), EAssetIndexFailureReason::None);
				continue;
			}

			TSharedPtr<Private::FSemanticSearchBuildCacheTask> Task;
			BuildsJobs.FindOrProduceAndApply(
				CacheKey,
				[&Asset, &Processor, &CacheKey]() -> TSharedRef<Private::FSemanticSearchBuildCacheTask>
				{
					return Private::FSemanticSearchBuildCacheTask::Create(Asset, Processor.ToSharedRef(), FCacheKey(CacheKey)).ToSharedRef();
				},
				[&Task](const TSharedRef<Private::FSemanticSearchBuildCacheTask>& InTask)
				{
					Task = InTask;
				});

			Entries.Add({ FAssetData(Asset), Task, MoveTemp(CacheKey) });
		}

		Private::FSemanticSearchBuildCacheTask::BatchGetRecordData(MoveTemp(Entries),
			[OnAssetResult](const FAssetData& Asset, Private::FEmbeddingDerivedData&& EmbData,
				Private::FCaptionDerivedData&& CapData, FString&& Error, EAssetIndexFailureReason Reason)
			{
				FAssetIndexingResult Result;
				Result.Embedding = MoveTemp(EmbData.Embedding);
				Result.Caption = MoveTemp(CapData.Caption);
				Result.Keywords = MoveTemp(CapData.Keywords);
				OnAssetResult(Asset, MoveTemp(Result), MoveTemp(Error), Reason);
			}, bBuildOnMiss);
	}

	void FAssetProcessorManager::BatchGetQuantizedIndexingData(
		TConstArrayView<FAssetData> Assets,
		const FIoHash& CodebookHash,
		TFunction<void(const FAssetData& Asset, FAssetIndexingResult&&, FString&&, EAssetIndexFailureReason)> OnAssetResult,
		bool bBuildOnMiss)
	{
		if (!ISemanticSearchModule::IsEnabled())
		{
			for (const FAssetData& Asset : Assets)
			{
				OnAssetResult(Asset, {}, FString(TEXT("Semantic search is disabled.")), EAssetIndexFailureReason::None);
			}
			return;
		}

		using namespace DerivedData;

		TArray<Private::FBatchDDCEntry> Entries;
		Entries.Reserve(Assets.Num());

		for (const FAssetData& Asset : Assets)
		{
			TSharedPtr<IAssetProcessor> Processor = GetProcessorForAsset(Asset);
			if (!Processor)
			{
				OnAssetResult(Asset, FAssetIndexingResult(), FString(TEXT("No processor")), EAssetIndexFailureReason::None);
				continue;
			}

			FCacheKey CacheKey = Private::FSemanticSearchBuildCacheTask::GenerateCacheKey(Asset, Processor.ToSharedRef());
			if (CacheKey == FCacheKey::Empty)
			{
				OnAssetResult(Asset, FAssetIndexingResult(), FString(TEXT("Invalid cache key")), EAssetIndexFailureReason::None);
				continue;
			}

			TSharedPtr<Private::FSemanticSearchBuildCacheTask> Task;
			BuildsJobs.FindOrProduceAndApply(
				CacheKey,
				[&Asset, &Processor, &CacheKey]() -> TSharedRef<Private::FSemanticSearchBuildCacheTask>
				{
					return Private::FSemanticSearchBuildCacheTask::Create(Asset, Processor.ToSharedRef(), FCacheKey(CacheKey)).ToSharedRef();
				},
				[&Task](const TSharedRef<Private::FSemanticSearchBuildCacheTask>& InTask)
				{
					Task = InTask;
				});

			Entries.Add({ FAssetData(Asset), Task, MoveTemp(CacheKey) });
		}

		Private::FSemanticSearchBuildCacheTask::BatchGetQuantizedRecordData(MoveTemp(Entries), CodebookHash,
			[OnAssetResult](const FAssetData& Asset, Private::FCaptionDerivedData&& CapData,
				Private::FQuantizedEmbeddingDerivedData&& QData, FString&& Error, EAssetIndexFailureReason Reason)
			{
				FAssetIndexingResult Result;
				Result.Caption = MoveTemp(CapData.Caption);
				Result.Keywords = MoveTemp(CapData.Keywords);
				Result.QuantizedCodes = MoveTemp(QData.QuantizedEmbedding);
				OnAssetResult(Asset, MoveTemp(Result), MoveTemp(Error), Reason);
			}, bBuildOnMiss);
	}

	void FAssetProcessorManager::RegisterAssetProcessor(TSharedRef<IAssetProcessor>&& AssetProcessor)
	{
		UClass& AssetClass = AssetProcessor->GetSupportedClass();

		if (!ensureMsgf(AssetClass.HasAnyClassFlags(CLASS_Native), TEXT("The asset processor only support native asset type. The unreal is not really made to properly support non native asset types.")))
		{
			return;
		}

		const FTopLevelAssetPath ClassPath = AssetClass.GetClassPathName();
		
		TSharedPtr<IAssetProcessor> ExistingAssetProcessor;
		{
			FReadScopeLock ReadLock(AssetTypeToProcessorLock);
			ExistingAssetProcessor = AssetTypeToProcessor.FindRef(ClassPath);
		}

		if (ExistingAssetProcessor)
		{
			UnregisterAssetProcessor(AssetClass);
		}

		TSharedPtr<IAssetProcessor> ProcessorPtr = AssetProcessor;
		{
			FWriteScopeLock WriteLock(AssetTypeToProcessorLock);
			AssetTypeToProcessor.Add(ClassPath, MoveTemp(AssetProcessor));
		}

		PopulateChildClassesCache(AssetClass, ProcessorPtr);
	}

	void FAssetProcessorManager::UnregisterAssetProcessor(UClass& Class)
	{
		{
			FWriteScopeLock WriteLock(AssetTypeToProcessorLock);
			AssetTypeToProcessor.Remove(Class.GetClassPathName());
		}

		PopulateChildClassesCache(Class, nullptr);
	}

	void FAssetProcessorManager::PopulateChildClassesCache(UClass& Class, TSharedPtr<IAssetProcessor> Processor)
	{
		IAssetRegistry& AR = IAssetRegistry::GetChecked();
		const FTopLevelAssetPath RootClassPath = Class.GetClassPathName();
		TSet<FTopLevelAssetPath> DerivedClassPaths;
		AR.GetDerivedClassNames({ RootClassPath }, {}, DerivedClassPaths);

		FWriteScopeLock WriteLock(AssetTypeToProcessorLock);
		for (const FTopLevelAssetPath& ChildClassPath : DerivedClassPaths)
		{
			if (ChildClassPath == RootClassPath)
			{
				continue;
			}
			if (Processor && Processor->SupportDerivedClasses())
			{
				AssetTypeToProcessor.Add(ChildClassPath, Processor);
			}
			else
			{
				AssetTypeToProcessor.Remove(ChildClassPath);
			}
		}
	}

	void FAssetProcessorManager::OnObjectsReinstanced(const TMap<UObject*, UObject*>& InReplacementObjects)
	{
		FWriteScopeLock WriteLock(AssetTypeToProcessorLock);
		TChunkedArray<TPair<FTopLevelAssetPath, TSharedPtr<IAssetProcessor>>> ProcessorsToAdd;
		for (auto It = AssetTypeToProcessor.CreateIterator(); It; ++It)
		{
			if (UObject* const* NewObject = InReplacementObjects.Find(FindObject<UClass>(nullptr, *It->Key.ToString())))
			{
				if (*NewObject)
				{
					if (const UClass* NewClass = Cast<const UClass>(*NewObject))
					{
						if (NewClass->HasAnyClassFlags(CLASS_Native))
						{
							ProcessorsToAdd.AddElement(TPair<FTopLevelAssetPath, TSharedPtr<IAssetProcessor>>(NewClass->GetClassPathName(), MoveTemp(It->Value)));
						}
					}
				}
				It.RemoveCurrent();
			}
		}

		AssetTypeToProcessor.Reserve(AssetTypeToProcessor.Num() + ProcessorsToAdd.Num());
		for (TPair<FTopLevelAssetPath, TSharedPtr<IAssetProcessor>>& Pair : ProcessorsToAdd)
		{
			AssetTypeToProcessor.Add(MoveTemp(Pair.Key), MoveTemp(Pair.Value));
		}
	}

	void FAssetProcessorManager::OnModuleUnloaded(TConstArrayView<UPackage*> UnloadingPackages)
	{
		FWriteScopeLock WriteLock(AssetTypeToProcessorLock);
		for (auto It = AssetTypeToProcessor.CreateIterator(); It ; ++It)
		{
			if (const UClass* Class = FindObject<UClass>(nullptr, *It->Key.ToString()))
			{
				if (UnloadingPackages.Contains(Class->GetPackage()))
				{
					It.RemoveCurrent();
				}
			}
		}
	}

	void FAssetProcessorManager::OnHotReloadComplete()
	{
		FWriteScopeLock WriteLock(AssetTypeToProcessorLock);
		for (auto It = AssetTypeToProcessor.CreateIterator(); It; ++It)
		{
			if (!FindObject<UClass>(nullptr, *It->Key.ToString()))
			{
				It.RemoveCurrent();
			}
		}
	}
}