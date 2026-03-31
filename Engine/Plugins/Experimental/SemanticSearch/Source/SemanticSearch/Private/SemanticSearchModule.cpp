// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchModule.h"

#include "AssetProcessorManager.h"
#include "AssetProcessors/AssetProcessorUtils.h"
#include "VectorIndex/FlatVectorIndex.h"

#include "Modules/ModuleManager.h"
#include "RemoteEmbeddingProvider.h"
#include "AssetRegistry/AssetRegistryModule.h"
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

	// Default to a flat index. Dimension is set when first embedding arrives.
	// Callers can replace this with a PQ index via SetVectorIndex().
	constexpr int32 DefaultDimension = 1536;
	FAssetProcessorManager::Get().SetVectorIndex(MakeShared<FFlatVectorIndex>(DefaultDimension));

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
	const int64 AssetID = GetAssetIndexID(AssetData);
	FAssetProcessorManager::Get().GetEmbeddingData(AssetData,
		[AssetID, AssetPath = AssetData.GetObjectPathString(), bBuildOnMiss](FAssetEmbeddingResult&& Result, FString&& Error) mutable
		{
			if (!Error.IsEmpty() || Result.Embedding.Num() == 0)
			{
				// "Not cached" on a cache-only query is expected — only warn when a full build was attempted
				if (bBuildOnMiss)
				{
					UE_LOG(LogSemanticSearch, Warning, TEXT("Indexing failed for %s: %s"), *AssetPath, Error.IsEmpty() ? TEXT("empty embedding") : *Error);
				}
				return;
			}
			if (TSharedPtr<IVectorIndex> VectorIndex = FAssetProcessorManager::Get().GetVectorIndex())
			{
				// Remove first so resaves and any BuildDerivedData-added entries don't create duplicates
				VectorIndex->Remove(AssetID);
				VectorIndex->Add(AssetID, Result.Embedding);
				UE_LOG(LogSemanticSearch, Log, TEXT("Indexed %s (%d dims, index size: %lld)"), *AssetPath, Result.Embedding.Num(), VectorIndex->GetCount());
			}
		}, bBuildOnMiss);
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
		UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetRenamed: neither path in indexed folder, ignoring"));
		return;
	}

	TSharedPtr<IVectorIndex> VectorIndex = FAssetProcessorManager::Get().GetVectorIndex();

	const int64 OldID = GetAssetIndexID(OldObjectPath);
	const int64 NewID = GetAssetIndexID(NewAssetData);

	UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetRenamed: OldID=%lld, NewID=%lld"), OldID, NewID);

	// Try to reuse the existing embedding from the index to avoid a round-trip to the backend
	TArray<float> Embedding;
	if (bOldInFolder && VectorIndex && VectorIndex->TryGetEmbedding(OldID, Embedding))
	{
		VectorIndex->Remove(OldID);
		if (bNewInFolder)
		{
			VectorIndex->Add(NewID, Embedding);
			UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetRenamed: reused embedding (%d dims) for %s -> %s (index size: %lld)"),
				Embedding.Num(), *OldObjectPath, *NewAssetData.GetObjectPathString(), VectorIndex->GetCount());
		}
		else
		{
			UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetRenamed: removed %s from index (moved out of indexed folder, index size: %lld)"),
				*OldObjectPath, VectorIndex->GetCount());
		}
	}
	else
	{
		// Embedding not in index (e.g. index was rebuilt without this asset) — fall back to full reindex
		if (bOldInFolder && VectorIndex)
		{
			const bool bRemoved = VectorIndex->Remove(OldID);
			UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetRenamed: embedding not in index for %s (Remove=%d)"), *OldObjectPath, bRemoved);
		}
		if (bNewInFolder)
		{
			UE_LOG(LogSemanticSearch, Log, TEXT("OnAssetRenamed: triggering full reindex for %s"), *NewAssetData.GetObjectPathString());
			TriggerIndexing(NewAssetData, CVarAutoIndexOnSave.GetValueOnGameThread());
		}
	}
}

void FSemanticSearchModule::OnAssetRemoved(const FAssetData& AssetData)
{
	if (IsInIndexedFolder(AssetData))
	{
		if (TSharedPtr<IVectorIndex> VectorIndex = FAssetProcessorManager::Get().GetVectorIndex())
		{
			VectorIndex->Remove(GetAssetIndexID(AssetData));
		}
	}
}

TSharedPtr<IEmbeddingProvider> FSemanticSearchModule::GetRegisteredEmbeddingProvider()
{
	return RegisteredEmbeddingProvider;
}

void FSemanticSearchModule::RegisterEmbeddingProvider(TUniquePtr<IEmbeddingProvider>&& EmbeddingProvider)
{
	RegisteredEmbeddingProvider = MakeShareable<IEmbeddingProvider>(EmbeddingProvider.Release());
}

void FSemanticSearchModule::SetVectorIndex(TSharedPtr<IVectorIndex> InIndex)
{
	FAssetProcessorManager::Get().SetVectorIndex(MoveTemp(InIndex));
}

void FSemanticSearchModule::IndexAsset(const FAssetData& AssetData)
{
	TriggerIndexing(AssetData, /*bBuildOnMiss=*/true);
}

}
