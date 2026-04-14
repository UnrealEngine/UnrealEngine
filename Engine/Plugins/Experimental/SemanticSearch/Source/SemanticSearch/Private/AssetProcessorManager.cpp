// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetProcessorManager.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "ISemanticSearchModule.h"
#include "Misc/ScopeRWLock.h"
#include "SemanticSearchDerivedDataBuilder.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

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

		if (FAssetRegistryModule* ARM = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
		{
			IAssetRegistry& AR = ARM->Get();
			OnAssetAddedHandle = AR.OnAssetAdded().AddRaw(this, &FAssetProcessorManager::InvalidateSupportedAssetCount);
			OnAssetRemovedHandle = AR.OnAssetRemoved().AddRaw(this, &FAssetProcessorManager::InvalidateSupportedAssetCount);
		}
	}
	
	FAssetProcessorManager::~FAssetProcessorManager()
	{
		FCoreUObjectDelegates::OnObjectsReinstanced.Remove(OnObjectsReinstancedHandle);
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Remove(OnModuleUnloadedHandle);
		FCoreUObjectDelegates::ReloadReinstancingCompleteDelegate.Remove(OnHotReloadCompleteHandle);

		if (FAssetRegistryModule* ARM = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
		{
			IAssetRegistry& AR = ARM->Get();
			AR.OnAssetAdded().Remove(OnAssetAddedHandle);
			AR.OnAssetRemoved().Remove(OnAssetRemovedHandle);
		}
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

	int32 FAssetProcessorManager::GetSupportedAssetCount() const
	{
		if (CachedSupportedAssetCount < 0)
		{
			CachedSupportedAssetCount = ComputeSupportedAssetCount();
		}
		return CachedSupportedAssetCount;
	}

	void FAssetProcessorManager::InvalidateSupportedAssetCount(const FAssetData&)
	{
		CachedSupportedAssetCount = -1;
	}

	void FAssetProcessorManager::InvalidateSupportedAssetCount()
	{
		CachedSupportedAssetCount = -1;
	}

	void FAssetProcessorManager::ClearBuildCache()
	{
		BuildsJobs.Empty();
	}

	int32 FAssetProcessorManager::ComputeSupportedAssetCount() const
	{
		// Collect all unique class paths that have a processor entry.
		// Derived classes are pre-populated by PopulateChildClassesCache.
		TSet<FTopLevelAssetPath> SupportedClassPaths;
		{
			FReadScopeLock ReadLock(AssetTypeToProcessorLock);
			for (const auto& Pair : AssetTypeToProcessor)
			{
				if (Pair.Value)
				{
					SupportedClassPaths.Add(Pair.Key);
				}
			}
		}

		int32 Total = 0;
		IAssetRegistry& AR = IAssetRegistry::GetChecked();
		for (const FTopLevelAssetPath& ClassPath : SupportedClassPaths)
		{
			TArray<FAssetData> Assets;
			AR.GetAssetsByClass(ClassPath, Assets, /*bSearchSubClasses=*/false);
			for (const FAssetData& Asset : Assets)
			{
				if (!Asset.IsRedirector() && ISemanticSearchModule::IsInIndexedFolder(Asset))
				{
					++Total;
				}
			}
		}
		return Total;
	}

	bool FAssetProcessorManager::GetOrCreateTask(const FAssetData& InAssetData, TFunctionRef<void(const TSharedRef<Private::FSemanticSearchBuildCacheTask>&)> InApply)
	{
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

	bool FAssetProcessorManager::StarCachingAsset(FAssetData&& InAssetData)
	{
		return GetOrCreateTask(InAssetData, [](const TSharedRef<Private::FSemanticSearchBuildCacheTask>& Task)
		{
			Task->CacheData();
		});
	}

	bool FAssetProcessorManager::GetCaptionData(const FAssetData& InAssetData, TUniqueFunction<void(FAssetCaptionResult&&, FString&&)>&& InOnDataAvailable)
	{
		return GetOrCreateTask(InAssetData, [&InOnDataAvailable](const TSharedRef<Private::FSemanticSearchBuildCacheTask>& Task)
		{
			Task->GetCaptionData([OnDataAvailable = MoveTemp(InOnDataAvailable)](Private::FCaptionDerivedData&& CaptionData, FString&& ErrorMessage) mutable
			{
				FAssetCaptionResult Result;
				Result.Caption   = MoveTemp(CaptionData.Caption);
				Result.Keywords  = MoveTemp(CaptionData.Keywords);
				OnDataAvailable(MoveTemp(Result), MoveTemp(ErrorMessage));
			});
		});
	}

	bool FAssetProcessorManager::GetQuantizedEmbeddingData(const FAssetData& InAssetData, const FIoHash& CodebookHash,
		TUniqueFunction<void(FAssetQuantizedEmbeddingResult&&, FString&&)>&& InOnDataAvailable, bool bBuildOnMiss)
	{
		return GetOrCreateTask(InAssetData, [&InOnDataAvailable, &CodebookHash, bBuildOnMiss](const TSharedRef<Private::FSemanticSearchBuildCacheTask>& Task)
		{
			Task->GetQuantizedEmbeddingData(CodebookHash,
				[OnDataAvailable = MoveTemp(InOnDataAvailable)](Private::FQuantizedEmbeddingDerivedData&& QuantizedData, FString&& ErrorMessage) mutable
				{
					FAssetQuantizedEmbeddingResult Result;
					Result.QuantizedCodes = MoveTemp(QuantizedData.QuantizedEmbedding);
					OnDataAvailable(MoveTemp(Result), MoveTemp(ErrorMessage));
				}, bBuildOnMiss);
		});
	}

	bool FAssetProcessorManager::GetEmbeddingData(const FAssetData& InAssetData, TUniqueFunction<void(FAssetEmbeddingResult&&, FString&&)>&& InOnDataAvailable, bool bBuildOnMiss)
	{
		return GetOrCreateTask(InAssetData, [&InOnDataAvailable, bBuildOnMiss](const TSharedRef<Private::FSemanticSearchBuildCacheTask>& Task)
		{
			Task->GetEmbeddingData([OnDataAvailable = MoveTemp(InOnDataAvailable)](Private::FEmbeddingDerivedData&& EmbeddingData, FString&& ErrorMessage) mutable
			{
				FAssetEmbeddingResult Result;
				Result.Embedding = MoveTemp(EmbeddingData.Embedding);
				OnDataAvailable(MoveTemp(Result), MoveTemp(ErrorMessage));
			}, bBuildOnMiss);
		});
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
		constexpr bool bRecursive = true;
		TArray<UClass*> DerivedClasses;
		GetDerivedClasses(&Class, DerivedClasses, bRecursive);

		FWriteScopeLock WriteLock(AssetTypeToProcessorLock);
		for (UClass* ChildClass : DerivedClasses)
		{
			if (ChildClass && ChildClass->HasAnyClassFlags(CLASS_Native))
			{
				if (Processor && Processor->SupportDerivedClasses())
				{
					AssetTypeToProcessor.Add(ChildClass->GetClassPathName(), Processor);
				}
				else
				{
					AssetTypeToProcessor.Remove(ChildClass->GetClassPathName());
				}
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