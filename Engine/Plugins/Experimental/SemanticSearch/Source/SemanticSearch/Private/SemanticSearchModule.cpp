// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchModule.h"

#include "AssetProcessorManager.h"
#include "AssetProcessors/AssetProcessorUtils.h"
#include "HybridSearchIndex.h"

#include "Modules/ModuleManager.h"
#include "RemoteEmbeddingProvider.h"
#include "Async/Async.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "HAL/ConsoleManager.h"

DEFINE_LOG_CATEGORY(LogSemanticSearch);

namespace UE::SemanticSearch::Private
{
IMPLEMENT_MODULE(FSemanticSearchModule, SemanticSearch)

static TAutoConsoleVariable<bool> CVarAutoIndexOnStartup(
	TEXT("SemanticSearch.AutoIndexOnStartup"),
	false,
	TEXT("When true, assets missing from the DDC cache are sent to the backend for indexing on editor startup. DDC hits always populate the FAISS index regardless."));

static TAutoConsoleVariable<bool> CVarAutoIndexOnSave(
	TEXT("SemanticSearch.AutoIndexOnSave"),
	true,
	TEXT("When true, assets are automatically re-indexed when saved or updated on disk."));

static TAutoConsoleVariable<FString> CVarIndexedPaths(
	TEXT("SemanticSearch.IndexedPaths"),
	TEXT("/Game/SemanticSearchTest/"),
	TEXT("Comma-separated list of content browser paths to include in the semantic search index. E.g. /Game/Folder1/,/Game/Folder2/"));

static TArray<FString> GetIndexedFolderPaths()
{
	TArray<FString> Paths;
	CVarIndexedPaths.GetValueOnGameThread().ParseIntoArray(Paths, TEXT(","), /*bCullEmpty=*/true);
	for (FString& Path : Paths)
	{
		Path.TrimStartAndEndInline();
	}
	return Paths;
}

static bool IsPathInIndexedFolders(const FString& Path)
{
	for (const FString& Folder : GetIndexedFolderPaths())
	{
		if (Path.StartsWith(Folder))
		{
			return true;
		}
	}
	return false;
}

FSemanticSearchModule& FSemanticSearchModule::Get()
{
	static const FName ModuleName(TEXT("SemanticSearch"));
	return FModuleManager::Get().GetModuleChecked<FSemanticSearchModule>(ModuleName);
}

bool FSemanticSearchModule::IsInIndexedFolder(const FAssetData& AssetData)
{
	return IsPathInIndexedFolders(AssetData.PackageName.ToString());
}

void FSemanticSearchModule::StartupModule()
{
	UE_LOG(LogSemanticSearch, Log, TEXT("SemanticSearch module starting up"));
	RegisteredEmbeddingProvider = MakeShared<FRemoteEmbeddingProvider>();
	RegisterDefaultAssetProcessors();

	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	AssetAddedDelegateHandle = AssetRegistry.OnAssetAdded().AddRaw(
		this, &FSemanticSearchModule::OnAssetAdded);
	AssetUpdatedOnDiskDelegateHandle = AssetRegistry.OnAssetUpdatedOnDisk().AddRaw(
		this, &FSemanticSearchModule::OnAssetUpdatedOnDisk);
	AssetRenamedDelegateHandle = AssetRegistry.OnAssetRenamed().AddRaw(
		this, &FSemanticSearchModule::OnAssetRenamed);
	AssetRemovedDelegateHandle = AssetRegistry.OnAssetRemoved().AddRaw(
		this, &FSemanticSearchModule::OnAssetRemoved);
}

void FSemanticSearchModule::ShutdownModule()
{
	UE_LOG(LogSemanticSearch, Log, TEXT("SemanticSearch module shutting down"));

	if (GEditor)
	{
		GEditor->GetTimerManager()->ClearTimer(DismissTimerHandle);
	}

	if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
	{
		IAssetRegistry& AssetRegistry = AssetRegistryModule->Get();
		AssetRegistry.OnAssetAdded().Remove(AssetAddedDelegateHandle);
		AssetRegistry.OnAssetUpdatedOnDisk().Remove(AssetUpdatedOnDiskDelegateHandle);
		AssetRegistry.OnAssetRenamed().Remove(AssetRenamedDelegateHandle);
		AssetRegistry.OnAssetRemoved().Remove(AssetRemovedDelegateHandle);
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
	if (IsInIndexedFolder(AssetData))
	{
		UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetAdded: %s"), *AssetData.GetObjectPathString());
		TriggerIndexing(AssetData, CVarAutoIndexOnStartup.GetValueOnGameThread());
	}
}

void FSemanticSearchModule::OnAssetUpdatedOnDisk(const FAssetData& AssetData)
{
	if (!CVarAutoIndexOnSave.GetValueOnGameThread())
	{
		return;
	}
	if (IsInIndexedFolder(AssetData))
	{
		UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetUpdatedOnDisk: %s"), *AssetData.GetObjectPathString());
		TriggerIndexing(AssetData, /*bBuildOnMiss=*/true);
	}
}

void FSemanticSearchModule::OnAssetRenamed(const FAssetData& NewAssetData, const FString& OldObjectPath)
{
	const bool bOldInFolder = IsPathInIndexedFolders(OldObjectPath);
	const bool bNewInFolder = IsInIndexedFolder(NewAssetData);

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
			TriggerIndexing(NewAssetData, CVarAutoIndexOnSave.GetValueOnGameThread());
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
		TriggerIndexing(NewAssetData, CVarAutoIndexOnSave.GetValueOnGameThread());
	}
}

void FSemanticSearchModule::OnAssetRemoved(const FAssetData& AssetData)
{
	if (IsInIndexedFolder(AssetData))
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

}
