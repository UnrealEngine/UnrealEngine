// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetProcessorManager.h"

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
	}

	FAssetProcessorManager::~FAssetProcessorManager()
	{
		FCoreUObjectDelegates::OnObjectsReinstanced.Remove(OnObjectsReinstancedHandle);
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Remove(OnModuleUnloadedHandle);
		FCoreUObjectDelegates::ReloadReinstancingCompleteDelegate.Remove(OnHotReloadCompleteHandle);
	}

	bool FAssetProcessorManager::GetOrCreateTask(const FAssetData& InAssetData, TFunctionRef<void(const TSharedRef<Private::FSemanticSearchBuildCacheTask>&)> InApply)
	{
		TSharedPtr<IAssetProcessor> AssetProcessor;
		{
			FReadScopeLock ReadLock(AssetTypeToProcessorLock);
			TSharedPtr<IAssetProcessor>* PtrToAssetProcessor = AssetTypeToProcessor.Find(InAssetData.AssetClassPath);
			if (PtrToAssetProcessor)
			{
				AssetProcessor = *PtrToAssetProcessor;
			}
		}

		// Walk parent classes if no exact match
		if (!AssetProcessor)
		{
			UClass* AssetClass = FindObject<UClass>(InAssetData.AssetClassPath);
			if (AssetClass)
			{
				FWriteScopeLock WriteLock(AssetTypeToProcessorLock);
				for (UClass* Super = AssetClass->GetSuperClass(); Super; Super = Super->GetSuperClass())
				{
					if (TSharedPtr<IAssetProcessor>* PtrToProcessor = AssetTypeToProcessor.Find(Super->GetClassPathName()))
					{
						if ((*PtrToProcessor)->SupportDerivedClasses())
						{
							AssetProcessor = *PtrToProcessor;
							AssetTypeToProcessor.Add(InAssetData.AssetClassPath, AssetProcessor);
							break;
						}
					}
				}
			}
		}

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

		{
			FWriteScopeLock WriteLock(AssetTypeToProcessorLock);
			AssetTypeToProcessor.Add(ClassPath, MoveTemp(AssetProcessor));
		}

		InvalidAssetChildClassesCache(AssetClass);

	}

	void FAssetProcessorManager::UnregisterAssetProcessor(UClass& Class)
	{
		{
			FWriteScopeLock WriteLock(AssetTypeToProcessorLock);
			AssetTypeToProcessor.Remove(Class.GetClassPathName());
		}

		InvalidAssetChildClassesCache(Class);
	}

	void FAssetProcessorManager::InvalidAssetChildClassesCache(UClass& Class)
	{
		// If slow due to non native maybe consider testing the handling the recursion by hand to stop early
		constexpr bool bRecursive = true;
		TArray<UClass*> DerivedClasses;
		GetDerivedClasses(&Class, DerivedClasses, bRecursive);


		FWriteScopeLock WriteLock(AssetTypeToProcessorLock);
		for (UClass* ChildClass : DerivedClasses)
		{
			if (ChildClass && ChildClass->HasAnyClassFlags(CLASS_Native))
			{
				AssetTypeToProcessor.Remove(ChildClass->GetClassPathName());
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