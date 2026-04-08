// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchModule.h"

#include "AssetProcessorManager.h"
#include "AssetProcessors/AssetProcessorUtils.h"
#include "HybridSearchIndex.h"
#include "TextIndex/BM25Index.h"

#include "Modules/ModuleManager.h"
#include "RemoteEmbeddingProvider.h"
#include "Async/Async.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Settings/SemanticSearchSettings.h"
#include "HAL/ConsoleManager.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY(LogSemanticSearch);

bool UE::SemanticSearch::ISemanticSearchModule::IsInIndexedFolder(const FAssetData& AssetData)
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	if (!Settings) { return false; }
	const FString PackagePath = AssetData.PackageName.ToString();
	for (const FDirectoryPath& Dir : Settings->IndexedPaths)
	{
		if (PackagePath.StartsWith(Dir.Path))
		{
			return true;
		}
	}
	return false;
}

namespace UE::SemanticSearch::Private
{
IMPLEMENT_MODULE(FSemanticSearchModule, SemanticSearch)

static FIoHash GetPackageSavedHash(const FAssetData& AssetData)
{
	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	TOptional<FAssetPackageData> PkgData = AssetRegistry.GetAssetPackageDataCopy(AssetData.PackageName);
	return PkgData ? PkgData->GetPackageSavedHash() : FIoHash();
}

FString FSemanticSearchModule::GetSavedIndexPath()
{
	return FPaths::EngineSavedDir() / TEXT("SemanticSearch") / TEXT("SearchIndex.bin");
}

FSemanticSearchModule& FSemanticSearchModule::Get()
{
	static const FName ModuleName(TEXT("SemanticSearch"));
	return FModuleManager::Get().GetModuleChecked<FSemanticSearchModule>(ModuleName);
}

void FSemanticSearchModule::StartupModule()
{
	UE_LOG(LogSemanticSearch, Log, TEXT("SemanticSearch module starting up"));
	RegisteredEmbeddingProvider = MakeShared<FRemoteEmbeddingProvider>();
	RegisterDefaultAssetProcessors();

	// Try to load saved index from disk
	FHybridSearchIndex& Index = FHybridSearchIndex::Get();
	const FString IndexPath = GetSavedIndexPath();
	if (Index.LoadFromFile(IndexPath, LoadedPackageHashes))
	{
		int64 VectorCount = Index.GetVectorIndex() ? Index.GetVectorIndex()->GetCount() : 0;
		int64 BM25Count = Index.GetBM25Index().GetCount();
		UE_LOG(LogSemanticSearch, Log, TEXT("Loaded saved index from %s (vector: %lld, BM25: %lld, hashes: %d)"),
			*IndexPath, VectorCount, BM25Count, LoadedPackageHashes.Num());
	}

	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	AssetAddedDelegateHandle = AssetRegistry.OnAssetAdded().AddRaw(
		this, &FSemanticSearchModule::OnAssetAdded);
	AssetUpdatedOnDiskDelegateHandle = AssetRegistry.OnAssetUpdatedOnDisk().AddRaw(
		this, &FSemanticSearchModule::OnAssetUpdatedOnDisk);
	AssetRenamedDelegateHandle = AssetRegistry.OnAssetRenamed().AddRaw(
		this, &FSemanticSearchModule::OnAssetRenamed);
	AssetRemovedDelegateHandle = AssetRegistry.OnAssetRemoved().AddRaw(
		this, &FSemanticSearchModule::OnAssetRemoved);
	FilesLoadedDelegateHandle = AssetRegistry.OnFilesLoaded().AddRaw(
		this, &FSemanticSearchModule::OnFilesLoaded);

	PreExitDelegateHandle = FCoreDelegates::OnEnginePreExit.AddRaw(
		this, &FSemanticSearchModule::SaveIndex);
}

void FSemanticSearchModule::ShutdownModule()
{
	UE_LOG(LogSemanticSearch, Log, TEXT("SemanticSearch module shutting down"));

	if (GEditor)
	{
		GEditor->GetTimerManager()->ClearTimer(DismissTimerHandle);
		GEditor->GetTimerManager()->ClearTimer(PeriodicSaveTimerHandle);
	}

	FCoreDelegates::OnEnginePreExit.Remove(PreExitDelegateHandle);

	if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
	{
		IAssetRegistry& AssetRegistry = AssetRegistryModule->Get();
		AssetRegistry.OnAssetAdded().Remove(AssetAddedDelegateHandle);
		AssetRegistry.OnAssetUpdatedOnDisk().Remove(AssetUpdatedOnDiskDelegateHandle);
		AssetRegistry.OnAssetRenamed().Remove(AssetRenamedDelegateHandle);
		AssetRegistry.OnAssetRemoved().Remove(AssetRemovedDelegateHandle);
		AssetRegistry.OnFilesLoaded().Remove(FilesLoadedDelegateHandle);
	}
}

void FSemanticSearchModule::TriggerIndexing(const FAssetData& AssetData, bool bBuildOnMiss)
{
	OnIndexingStarted();

	bool bStarted = FAssetProcessorManager::Get().GetEmbeddingData(AssetData,
		[Asset = FAssetData(AssetData), bBuildOnMiss](FAssetEmbeddingResult&& EmbeddingResult, FString&& Error) mutable
		{
			if (!Error.IsEmpty() || EmbeddingResult.Embedding.IsEmpty())
			{
				FHybridSearchIndex::Get().MarkFailed(GetAssetIndexID(Asset));
				if (bBuildOnMiss)
				{
					UE_LOG(LogSemanticSearch, Warning, TEXT("Indexing failed for %s: %s"),
						*Asset.GetObjectPathString(),
						Error.IsEmpty() ? TEXT("empty embedding") : *Error);
				}
				FSemanticSearchModule::Get().OnIndexingFinished(false);
				return;
			}

			FAssetProcessorManager::Get().GetCaptionData(Asset,
				[Asset, Embedding = MoveTemp(EmbeddingResult.Embedding)](FAssetCaptionResult&& CaptionResult, FString&& CaptionError) mutable
				{
					FHybridSearchIndex& Index = FHybridSearchIndex::Get();
					Index.Remove(Asset);
					Index.Add(Asset, Embedding, CaptionResult.Caption, CaptionResult.Keywords);
					UE_LOG(LogSemanticSearch, Log, TEXT("Indexed %s (%d dims, index size: %lld)"),
						*Asset.GetObjectPathString(), Embedding.Num(),
						Index.GetVectorIndex() ? Index.GetVectorIndex()->GetCount() : 0);
					FSemanticSearchModule::Get().OnIndexingFinished(true);
				});
		}, bBuildOnMiss);

	if (!bStarted)
	{
		// Unsupported asset type
		--IndexingTotal;
		UpdateProgressNotification();

		if (IndexingCompleted + IndexingFailed >= IndexingTotal && GEditor)
		{
			GEditor->GetTimerManager()->SetTimer(DismissTimerHandle,
				FTimerDelegate::CreateRaw(this, &FSemanticSearchModule::DismissProgressNotification),
				5.0f, /*bLoop=*/false);
		}
	}
}

void FSemanticSearchModule::OnAssetAdded(const FAssetData& AssetData)
{
	if (AssetData.IsRedirector() || !IsInIndexedFolder(AssetData)) { return; }

	FHybridSearchIndex& Index = FHybridSearchIndex::Get();
	if (!LoadedPackageHashes.IsEmpty() && Index.Contains(AssetData))
	{
		// Already in index (loaded from disk) — check staleness via loaded hashes
		const int64 ID = GetAssetIndexID(AssetData);
		FIoHash StoredHash;
		if (LoadedPackageHashes.RemoveAndCopyValue(ID, StoredHash))
		{
			FIoHash CurrentHash = GetPackageSavedHash(AssetData);
			if (StoredHash == CurrentHash)
			{
				return; // Up to date, skip
			}
		}
	}

	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetAdded: %s"), *AssetData.GetObjectPathString());
	TriggerIndexing(AssetData, Settings && Settings->bBuildUncachedOnStartup);
}

void FSemanticSearchModule::OnAssetUpdatedOnDisk(const FAssetData& AssetData)
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	if (!Settings || !Settings->bAutoIndexOnSave)
	{
		return;
	}
	if (!AssetData.IsRedirector() && ISemanticSearchModule::IsInIndexedFolder(AssetData))
	{
		UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetUpdatedOnDisk: %s"), *AssetData.GetObjectPathString());
		TriggerIndexing(AssetData, /*bBuildOnMiss=*/true);
	}
}

void FSemanticSearchModule::OnAssetRenamed(const FAssetData& NewAssetData, const FString& OldObjectPath)
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	auto IsPathInIndexedFolders = [Settings](const FString& Path) -> bool
	{
		if (!Settings) { return false; }
		for (const FDirectoryPath& Dir : Settings->IndexedPaths)
		{
			if (Path.StartsWith(Dir.Path)) { return true; }
		}
		return false;
	};
	const bool bOldInFolder = IsPathInIndexedFolders(OldObjectPath);
	const bool bNewInFolder = ISemanticSearchModule::IsInIndexedFolder(NewAssetData);

	UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetRenamed: %s -> %s (OldInFolder=%d, NewInFolder=%d)"),
		*OldObjectPath, *NewAssetData.GetObjectPathString(), bOldInFolder, bNewInFolder);

	if (!bOldInFolder && !bNewInFolder)
	{
		return;
	}

	FHybridSearchIndex& Index = FHybridSearchIndex::Get();

	if (bOldInFolder && bNewInFolder)
	{
		if (Index.Update(NewAssetData, OldObjectPath))
		{
			UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetRenamed: updated index for %s -> %s"),
				*OldObjectPath, *NewAssetData.GetObjectPathString());
		}
		else
		{
			UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetRenamed: not in index, triggering full reindex for %s"),
				*NewAssetData.GetObjectPathString());
			TriggerIndexing(NewAssetData, Settings && Settings->bAutoIndexOnSave);
		}
	}
	else if (bOldInFolder)
	{
		UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetRenamed: removed %s from index (moved out of indexed folder)"),
			*OldObjectPath);
		Index.Remove(OldObjectPath);
	}
	else
	{
		UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetRenamed: moved into indexed folder, indexing %s"),
			*NewAssetData.GetObjectPathString());
		TriggerIndexing(NewAssetData, Settings && Settings->bAutoIndexOnSave);
	}
}

void FSemanticSearchModule::OnAssetRemoved(const FAssetData& AssetData)
{
	if (ISemanticSearchModule::IsInIndexedFolder(AssetData))
	{
		FHybridSearchIndex::Get().Remove(AssetData);
	}
}

TSharedPtr<IEmbeddingProvider> FSemanticSearchModule::GetEmbeddingProvider() const
{
	return RegisteredEmbeddingProvider;
}

void FSemanticSearchModule::RegisterEmbeddingProvider(TUniquePtr<IEmbeddingProvider>&& EmbeddingProvider)
{
	RegisteredEmbeddingProvider = MakeShareable<IEmbeddingProvider>(EmbeddingProvider.Release());
}

void FSemanticSearchModule::IndexAsset(const FAssetData& AssetData)
{
	TriggerIndexing(AssetData, /*bBuildOnMiss=*/true);
}

void FSemanticSearchModule::OnIndexingStarted()
{
	++IndexingTotal;

	if (!ProgressHandle.IsValid())
	{
		ProgressHandle = FSlateNotificationManager::Get().StartProgressNotification(
			FText::FromString(FString::Printf(TEXT("Indexed 0/%d"), IndexingTotal)), IndexingTotal);
	}
	else
	{
		UpdateProgressNotification();
	}

	if (DismissTimerHandle.IsValid() && GEditor)
	{
		GEditor->GetTimerManager()->ClearTimer(DismissTimerHandle);
	}
}

void FSemanticSearchModule::OnIndexingFinished(bool bSuccess)
{
	AsyncTask(ENamedThreads::GameThread, [this, bSuccess]()
	{
		if (bSuccess)
		{
			++IndexingCompleted;
		}
		else
		{
			++IndexingFailed;
		}

		UpdateProgressNotification();

		if (IndexingCompleted + IndexingFailed >= IndexingTotal && GEditor)
		{
			GEditor->GetTimerManager()->SetTimer(DismissTimerHandle,
				FTimerDelegate::CreateRaw(this, &FSemanticSearchModule::DismissProgressNotification),
				5.0f, /*bLoop=*/false);
		}
	});
}

void FSemanticSearchModule::UpdateProgressNotification()
{
	if (!ProgressHandle.IsValid())
	{
		return;
	}

	FString Text;
	if (IndexingFailed > 0)
	{
		Text = FString::Printf(TEXT("Indexed %d/%d | Failed %d"),
			IndexingCompleted, IndexingTotal, IndexingFailed);
	}
	else
	{
		Text = FString::Printf(TEXT("Indexed %d/%d"),
			IndexingCompleted, IndexingTotal);
	}

	FSlateNotificationManager::Get().UpdateProgressNotification(
		ProgressHandle, IndexingCompleted + IndexingFailed, IndexingTotal,
		FText::FromString(Text));
}

void FSemanticSearchModule::DismissProgressNotification()
{
	if (ProgressHandle.IsValid())
	{
		FSlateNotificationManager::Get().CancelProgressNotification(ProgressHandle);
		ProgressHandle = FProgressNotificationHandle();
	}
	IndexingTotal = 0;
	IndexingCompleted = 0;
	IndexingFailed = 0;
}

void FSemanticSearchModule::OnFilesLoaded()
{
	// Anything left in LoadedPackageHashes was not seen during OnAssetAdded — the asset was deleted
	if (!LoadedPackageHashes.IsEmpty())
	{
		FHybridSearchIndex& Index = FHybridSearchIndex::Get();
		for (const auto& [ID, Hash] : LoadedPackageHashes)
		{
			Index.Remove(ID);
		}
		UE_LOG(LogSemanticSearch, Log, TEXT("Removed %d orphaned entries from loaded index"), LoadedPackageHashes.Num());
		LoadedPackageHashes.Empty();
	}

	SaveIndex();
	// Start periodic save timer
	if (GEditor)
	{
		static constexpr float PeriodicSaveIntervalSeconds = 300.0f; // 5 minutes
		GEditor->GetTimerManager()->SetTimer(PeriodicSaveTimerHandle,
			FTimerDelegate::CreateRaw(this, &FSemanticSearchModule::SaveIndex),
			PeriodicSaveIntervalSeconds, /*bLoop=*/true);
	}
}

void FSemanticSearchModule::SaveIndex()
{
	FHybridSearchIndex& Index = FHybridSearchIndex::Get();
	if (!Index.IsInitialized())
	{
		return;
	}

	// Generate package hashes for all currently indexed assets
	TMap<int64, FIoHash> PackageHashes;
	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	AssetRegistry.EnumerateAllAssets([&Index, &PackageHashes, &AssetRegistry](const FAssetData& AssetData)
	{
		if (Index.Contains(AssetData))
		{
			TOptional<FAssetPackageData> PkgData = AssetRegistry.GetAssetPackageDataCopy(AssetData.PackageName);
			if (PkgData)
			{
				const int64 ID = GetAssetIndexID(AssetData);
				PackageHashes.Add(ID, PkgData->GetPackageSavedHash());
			}
		}
		return true;
	});

	const FString IndexPath = GetSavedIndexPath();
	if (Index.SaveToFile(IndexPath, PackageHashes))
	{
		int64 VectorCount = Index.GetVectorIndex() ? Index.GetVectorIndex()->GetCount() : 0;
		int64 BM25Count = Index.GetBM25Index().GetCount();
		UE_LOG(LogSemanticSearch, Log, TEXT("Saved index to %s (vector: %lld, BM25: %lld, hashes: %d)"),
			*IndexPath, VectorCount, BM25Count, PackageHashes.Num());
	}
	else
	{
		UE_LOG(LogSemanticSearch, Warning, TEXT("Failed to save index to %s"), *IndexPath);
	}
}

}
