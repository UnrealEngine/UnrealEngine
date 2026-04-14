// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchModule.h"

#include "AssetProcessorManager.h"
#include "AssetProcessors/AssetProcessorUtils.h"
#include "HybridSearchIndex.h"
#include "TextIndex/BM25Index.h"
#include "Interfaces/IQuantizedVectorIndex.h"
#include "VectorIndex/VectorIndexFactory.h"

#include "Modules/ModuleManager.h"
#include "RemoteEmbeddingProvider.h"
#include "Async/Async.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Settings/SemanticSearchSettings.h"
#include "HAL/ConsoleManager.h"
#include "Misc/Paths.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY(LogSemanticSearch);

void USemanticSearchSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.MemberProperty
		&& PropertyChangedEvent.MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(USemanticSearchSettings, IndexedPaths))
	{
		UE::SemanticSearch::FAssetProcessorManager::Get().InvalidateSupportedAssetCount();
		UE::SemanticSearch::Private::FSemanticSearchModule::Get().IndexAllAssets(/*bForceBuild=*/true);
	}
}

bool UE::SemanticSearch::ISemanticSearchModule::IsInIndexedFolder(FStringView PackagePath)
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	if (!Settings) { return false; }
	for (const FDirectoryPath& Dir : Settings->IndexedPaths)
	{
		if (PackagePath.StartsWith(Dir.Path))
		{
			return true;
		}
	}
	return false;
}

bool UE::SemanticSearch::ISemanticSearchModule::IsInIndexedFolder(const FAssetData& AssetData)
{
	return IsInIndexedFolder(AssetData.PackageName.ToString());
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
	return FPaths::ProjectSavedDir() / TEXT("SemanticSearch") / TEXT("SearchIndex.bin");
}

FSemanticSearchModule& FSemanticSearchModule::Get()
{
	static const FName ModuleName(TEXT("SemanticSearch"));
	return FModuleManager::Get().GetModuleChecked<FSemanticSearchModule>(ModuleName);
}

void FSemanticSearchModule::StartupModule()
{
	UE_LOGF(LogSemanticSearch, Log, "SemanticSearch module starting up");
	RegisteredEmbeddingProvider = MakeShared<FRemoteEmbeddingProvider>();
	RegisterDefaultAssetProcessors();

	// Try to load saved index from disk
	FHybridSearchIndex& Index = FHybridSearchIndex::Get();
	const FString IndexPath = GetSavedIndexPath();
	if (Index.LoadFromFile(IndexPath, LoadedPackageHashes))
	{
		int64 VectorCount = Index.GetVectorIndex() ? Index.GetVectorIndex()->GetCount() : 0;
		int64 BM25Count = Index.GetBM25Index().GetCount();
		UE_LOGF(LogSemanticSearch, Log, "Loaded saved index from %ls (vector: %lld, BM25: %lld, hashes: %d)",
			*IndexPath, VectorCount, BM25Count, LoadedPackageHashes.Num());
	}

	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	AssetAddedDelegateHandle = AssetRegistry.OnAssetAdded().AddRaw(
		this, &FSemanticSearchModule::OnAssetAdded);
	PackageSavedDelegateHandle = UPackage::PackageSavedWithContextEvent.AddRaw(
		this, &FSemanticSearchModule::OnPackageSaved);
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
	UE_LOGF(LogSemanticSearch, Log, "SemanticSearch module shutting down");

	if (GEditor)
	{
		GEditor->GetTimerManager()->ClearTimer(DismissTimerHandle);
		GEditor->GetTimerManager()->ClearTimer(PeriodicSaveTimerHandle);
		for (TPair<FName, FTimerHandle>& Pair : PendingPackageSavedTimers)
		{
			GEditor->GetTimerManager()->ClearTimer(Pair.Value);
		}
		PendingPackageSavedTimers.Empty();
	}

	FCoreDelegates::OnEnginePreExit.Remove(PreExitDelegateHandle);

	if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
	{
		IAssetRegistry& AssetRegistry = AssetRegistryModule->Get();
		AssetRegistry.OnAssetAdded().Remove(AssetAddedDelegateHandle);
		UPackage::PackageSavedWithContextEvent.Remove(PackageSavedDelegateHandle);
		AssetRegistry.OnAssetRenamed().Remove(AssetRenamedDelegateHandle);
		AssetRegistry.OnAssetRemoved().Remove(AssetRemovedDelegateHandle);
		AssetRegistry.OnFilesLoaded().Remove(FilesLoadedDelegateHandle);
	}
}

void FSemanticSearchModule::TriggerIndexing(const FAssetData& AssetData, bool bBuildOnMiss)
{
	if (!FAssetProcessorManager::Get().GetProcessorForAsset(AssetData))
	{
		return;
	}
	OnIndexingStarted();

	const uint32 CapturedEpoch = IndexingEpoch;

	// Check up front if we're on a quantized index
	FHybridSearchIndex& Index = FHybridSearchIndex::Get();
	TSharedPtr<IVectorIndex> VectorIndex = Index.GetVectorIndex();
	const bool bQuantized = VectorIndex && VectorIndex->SupportsQuantization() && VectorIndex->IsTrained();

	// Step 1: Fetch caption (always needed for both flat and quantized paths)
	bool bStarted = FAssetProcessorManager::Get().GetCaptionData(AssetData,
		[Asset = FAssetData(AssetData), bBuildOnMiss, bQuantized, CapturedEpoch](FAssetCaptionResult&& CaptionResult, FString&& CaptionError) mutable
		{
			if (bQuantized)
			{
				// Step 2a (quantized): Get quantized codes (DDC hit or build on miss)
				FHybridSearchIndex& Index = FHybridSearchIndex::Get();
				TSharedPtr<IVectorIndex> VectorIndex = Index.GetVectorIndex();
				if (VectorIndex && VectorIndex->SupportsQuantization() && VectorIndex->IsTrained())
				{
					auto* QuantizedIndex = static_cast<IQuantizedVectorIndex*>(VectorIndex.Get());
					FIoHash CodebookHash = QuantizedIndex->GetCodebookHash();

					bool bStarted = FAssetProcessorManager::Get().GetQuantizedEmbeddingData(Asset, CodebookHash,
						[Asset, CaptionResult = MoveTemp(CaptionResult), CapturedEpoch](
							FAssetQuantizedEmbeddingResult&& QuantizedResult, FString&& QuantizedError) mutable
						{
							if (QuantizedResult.QuantizedCodes.Num() > 0)
							{
								FHybridSearchIndex& Index = FHybridSearchIndex::Get();
								Index.Remove(Asset);
								Index.AddQuantized(Asset, QuantizedResult.QuantizedCodes, CaptionResult.Caption, CaptionResult.Keywords);

								UE_LOGF(LogSemanticSearch, Log, "Indexed %ls (quantized, index size: %lld)",
									*Asset.GetObjectPathString(),
									Index.GetVectorIndex() ? Index.GetVectorIndex()->GetCount() : 0);
								FSemanticSearchModule::Get().OnIndexingFinished(true, CapturedEpoch);
							}
							else
							{
								FHybridSearchIndex::Get().MarkFailed(GetAssetIndexID(Asset));
								UE_LOGF(LogSemanticSearch, Warning, "Failed to get quantized codes for %ls: %ls",
									*Asset.GetObjectPathString(), *QuantizedError);
								FSemanticSearchModule::Get().OnIndexingFinished(false, CapturedEpoch);
							}
						}, bBuildOnMiss);
					if (!bStarted)
					{
						FSemanticSearchModule::Get().OnIndexingFinished(false, CapturedEpoch);
					}
					return;
				}
			}

			// Step 2b (flat or index changed): fetch embedding and add
			bool bStarted = FAssetProcessorManager::Get().GetEmbeddingData(Asset,
				[Asset, CaptionResult = MoveTemp(CaptionResult), bBuildOnMiss, CapturedEpoch](
					FAssetEmbeddingResult&& EmbeddingResult, FString&& Error) mutable
				{
					if (!Error.IsEmpty() || EmbeddingResult.Embedding.IsEmpty())
					{
						FHybridSearchIndex::Get().MarkFailed(GetAssetIndexID(Asset));
						if (bBuildOnMiss)
						{
							UE_LOGF(LogSemanticSearch, Warning, "Indexing failed for %ls: %ls",
								*Asset.GetObjectPathString(),
								Error.IsEmpty() ? TEXT("empty embedding") : *Error);
						}
						FSemanticSearchModule::Get().OnIndexingFinished(false, CapturedEpoch);
						return;
					}

					FHybridSearchIndex& Index = FHybridSearchIndex::Get();
					Index.Remove(Asset);
					Index.Add(Asset, EmbeddingResult.Embedding, CaptionResult.Caption, CaptionResult.Keywords);

					UE_LOGF(LogSemanticSearch, Log, "Indexed %ls (%d dims, index size: %lld)",
						*Asset.GetObjectPathString(), EmbeddingResult.Embedding.Num(),
						Index.GetVectorIndex() ? Index.GetVectorIndex()->GetCount() : 0);
					FSemanticSearchModule::Get().OnIndexingFinished(true, CapturedEpoch);
				}, bBuildOnMiss);
			if (!bStarted)
			{
				FSemanticSearchModule::Get().OnIndexingFinished(false, CapturedEpoch);
			}
		});

	if (!bStarted)
	{
		FSemanticSearchModule::Get().OnIndexingFinished(false, CapturedEpoch);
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
	UE_LOGF(LogSemanticSearch, Log, "OnAssetAdded: %ls", *AssetData.GetObjectPathString());
	TriggerIndexing(AssetData, Settings && Settings->bBuildUncachedOnStartup);
}

void FSemanticSearchModule::OnPackageSaved(const FString& PackageFileName, UPackage* Package, FObjectPostSaveContext ObjectSaveContext)
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	if (!Settings || !Settings->bAutoIndexOnSave)
	{
		return;
	}

	if (!IsInIndexedFolder(Package->GetName()))
	{
		return;
	}

	FName PackageName = Package->GetFName();
	FIoHash SavedHash = Package->GetSavedHash();
	UE_LOGF(LogSemanticSearch, Log, "OnPackageSaved: %ls (deferring until AR matches hash)", *PackageName.ToString());

	// Defer so the AssetRegistry has time to update its data for the saved package.
	// Timer callbacks run on the game thread via FTimerManager::Tick.
	if (!GEditor)
	{
		return;
	}
	constexpr int32 InitialRetryCount = 0;
	FTimerHandle& Handle = PendingPackageSavedTimers.FindOrAdd(PackageName);
	GEditor->GetTimerManager()->SetTimer(Handle,
		FTimerDelegate::CreateRaw(this, &FSemanticSearchModule::OnPackageSavedDeferred, PackageName, SavedHash, InitialRetryCount),
		0.1f, /*bLoop=*/false);
}

void FSemanticSearchModule::OnPackageSavedDeferred(FName PackageName, FIoHash ExpectedHash, int32 RetryCount)
{
	check(IsInGameThread());
	static constexpr int32 MaxRetries = 10;

	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

	FAssetPackageData AssetPackageData;
	UE::AssetRegistry::EExists Result = AssetRegistry.TryGetAssetPackageData(PackageName, AssetPackageData);
	if (Result != UE::AssetRegistry::EExists::Exists || AssetPackageData.GetPackageSavedHash() != ExpectedHash)
	{
		if (RetryCount < MaxRetries)
		{
			UE_LOGF(LogSemanticSearch, Verbose, "OnPackageSavedDeferred: AR not up to date for %ls yet, retrying (%d/%d)",
				*PackageName.ToString(), RetryCount + 1, MaxRetries);
			if (GEditor)
			{
				FTimerHandle& Handle = PendingPackageSavedTimers.FindOrAdd(PackageName);
				GEditor->GetTimerManager()->SetTimer(Handle,
					FTimerDelegate::CreateRaw(this, &FSemanticSearchModule::OnPackageSavedDeferred, PackageName, ExpectedHash, RetryCount + 1),
					0.1f, /*bLoop=*/false);
			}
		}
		else
		{
			UE_LOGF(LogSemanticSearch, Warning, "OnPackageSavedDeferred: AR hash never matched for %ls after %d retries, giving up",
				*PackageName.ToString(), MaxRetries);
			PendingPackageSavedTimers.Remove(PackageName);
		}

		return;
	}

	PendingPackageSavedTimers.Remove(PackageName);

	TArray<FAssetData> Assets;
	AssetRegistry.GetAssetsByPackageName(PackageName, Assets);
	for (const FAssetData& AssetData : Assets)
	{
		if (IsInIndexedFolder(AssetData))
		{
			UE_LOGF(LogSemanticSearch, Log, "OnPackageSavedDeferred: indexing %ls", *AssetData.GetObjectPathString());
			TriggerIndexing(AssetData, /*bBuildOnMiss=*/true);
		}
	}
}

void FSemanticSearchModule::OnAssetRenamed(const FAssetData& NewAssetData, const FString& OldObjectPath)
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	const bool bOldInFolder = IsInIndexedFolder(OldObjectPath);
	const bool bNewInFolder = IsInIndexedFolder(NewAssetData);

	UE_LOGF(LogSemanticSearch, Log, "OnAssetRenamed: %ls -> %ls (OldInFolder=%d, NewInFolder=%d)",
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
			UE_LOGF(LogSemanticSearch, Log, "OnAssetRenamed: updated index for %ls -> %ls",
				*OldObjectPath, *NewAssetData.GetObjectPathString());
		}
		else
		{
			UE_LOGF(LogSemanticSearch, Log, "OnAssetRenamed: not in index, triggering full reindex for %ls",
				*NewAssetData.GetObjectPathString());
			TriggerIndexing(NewAssetData, Settings && Settings->bAutoIndexOnSave);
		}
	}
	else if (bOldInFolder)
	{
		UE_LOGF(LogSemanticSearch, Log, "OnAssetRenamed: removed %ls from index (moved out of indexed folder)",
			*OldObjectPath);
		Index.Remove(OldObjectPath);
	}
	else
	{
		UE_LOGF(LogSemanticSearch, Log, "OnAssetRenamed: moved into indexed folder, indexing %ls",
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

void FSemanticSearchModule::OnIndexingFinished(bool bSuccess, uint32 Epoch)
{
	AsyncTask(ENamedThreads::GameThread, [this, bSuccess, Epoch]()
	{
		if (Epoch != IndexingEpoch)
		{
			return;
		}

		if (bSuccess)
		{
			++IndexingCompleted;
		}
		else
		{
			++IndexingFailed;
		}

		UpdateProgressNotification();

		if ((IndexingCompleted + IndexingFailed) % 50 == 0)
		{
			FHybridSearchIndex::Get().OnIndexChanged.Broadcast(true);
		}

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

	if (IndexingCompleted >= SaveIndexThreshold)
	{
		SaveIndex();
	}

	IndexingTotal = 0;
	IndexingCompleted = 0;
	IndexingFailed = 0;

	FHybridSearchIndex::Get().OnIndexChanged.Broadcast(true);
}

void FSemanticSearchModule::ResetProgressState()
{
	++IndexingEpoch;

	if (GEditor)
	{
		GEditor->GetTimerManager()->ClearTimer(DismissTimerHandle);
	}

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
	// Guard against OnFilesLoaded being called multiple times by the asset registry
	if (bFilesLoaded)
	{
		return;
	}
	bFilesLoaded = true;

	// Anything left in LoadedPackageHashes was not seen during OnAssetAdded — the asset was deleted
	if (!LoadedPackageHashes.IsEmpty())
	{
		FHybridSearchIndex& Index = FHybridSearchIndex::Get();
		for (const auto& [ID, Hash] : LoadedPackageHashes)
		{
			Index.Remove(ID);
		}
		UE_LOGF(LogSemanticSearch, Log, "Removed %d orphaned entries from loaded index", LoadedPackageHashes.Num());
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

FSemanticSearchIndexStats FSemanticSearchModule::GetIndexStats() const
{
	FSemanticSearchIndexStats Stats;

	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	Stats.IndexType = Settings ? Settings->IndexType : ESemanticSearchIndexType::Flat;

	FHybridSearchIndex& Index = FHybridSearchIndex::Get();
	TSharedPtr<IVectorIndex> VectorIndex = Index.GetVectorIndex();
	if (VectorIndex)
	{
		Stats.VectorCount = static_cast<int32>(VectorIndex->GetCount());
		Stats.Dimension = VectorIndex->GetDimension();
		Stats.bIsTrained = VectorIndex->IsTrained();
		Stats.EstimatedVectorMemoryBytes = VectorIndex->EstimateMemoryBytes();
	}

	Stats.BM25Count = static_cast<int32>(Index.GetBM25Index().GetCount());
	Stats.EstimatedBM25MemoryBytes = Index.GetBM25Index().EstimateMemoryBytes();
	Stats.FailedCount = Index.GetFailedCount();
	Stats.SupportedAssetCount = FAssetProcessorManager::Get().GetSupportedAssetCount();
	Stats.bIsIndexing = ProgressHandle.IsValid() && IndexingTotal > 0 && (IndexingCompleted + IndexingFailed) < IndexingTotal;

	return Stats;
}

void FSemanticSearchModule::SwitchIndexType(ESemanticSearchIndexType NewType)
{
	if (bIsSwitchingIndexType)
	{
		UE_LOGF(LogSemanticSearch, Warning, "SwitchIndexType: Already switching, ignoring request");
		return;
	}

	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	if (!Settings || Settings->IndexType == NewType)
	{
		return;
	}

	bIsSwitchingIndexType = true;

	if (NewType == ESemanticSearchIndexType::Flat)
	{
		SwitchToFlatIndex();
	}
	else
	{
		SwitchToQuantizedIndex(NewType);
	}
}

void FSemanticSearchModule::SwitchToFlatIndex()
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	TSharedPtr<IVectorIndex> CurrentIndex = FHybridSearchIndex::Get().GetVectorIndex();
	const int32 Dimension = CurrentIndex ? CurrentIndex->GetDimension() : 0;

	// Create new empty flat index and swap it in
	TSharedPtr<IVectorIndex> NewIndex = CreateVectorIndex(ESemanticSearchIndexType::Flat, Dimension, Settings);
	FHybridSearchIndex::Get().SetVectorIndex(NewIndex);

	USemanticSearchSettings* MutableSettings = GetMutableDefault<USemanticSearchSettings>();
	MutableSettings->IndexType = ESemanticSearchIndexType::Flat;
	MutableSettings->SaveConfig();

	UE_LOGF(LogSemanticSearch, Log, "Switched to Flat index, re-indexing all assets from DDC...");
	bIsSwitchingIndexType = false;

	// Re-index all assets — TriggerIndexing fetches embeddings from DDC
	IndexAllAssets(/*bForceBuild=*/true);
}

void FSemanticSearchModule::SwitchToQuantizedIndex(ESemanticSearchIndexType NewType, bool bForceTrain)
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	FHybridSearchIndex& Index = FHybridSearchIndex::Get();
	TSharedPtr<IVectorIndex> CurrentIndex = Index.GetVectorIndex();
	const int32 Dimension = CurrentIndex ? CurrentIndex->GetDimension() : 0;

	if (Dimension == 0)
	{
		UE_LOGF(LogSemanticSearch, Warning, "SwitchToQuantizedIndex: Current index dimension zero, cannot switch");
		bIsSwitchingIndexType = false;
		FHybridSearchIndex::Get().OnIndexChanged.Broadcast(false);
		return;
	}

	// Try to load existing codebook to skip training (unless forced)
	TSharedPtr<IVectorIndex> NewIndex;
	if (!bForceTrain)
	{
		const FString CodebookPath = FHybridSearchIndex::GetCodebookPath(NewType);
		TArray<uint8> CodebookData;
		if (FFileHelper::LoadFileToArray(CodebookData, *CodebookPath))
		{
			NewIndex = DeserializeCodebook(NewType, CodebookData, Dimension);
			if (NewIndex)
			{
				UE_LOGF(LogSemanticSearch, Log, "Loaded existing codebook from %ls, skipping training", *CodebookPath);
			}
		}
	}

	if (NewIndex)
	{
		// Codebook loaded — swap in the trained index and re-index from DDC
		Index.SetVectorIndex(NewIndex);

		USemanticSearchSettings* MutableSettings = GetMutableDefault<USemanticSearchSettings>();
		MutableSettings->IndexType = NewType;
		MutableSettings->SaveConfig();

		UE_LOGF(LogSemanticSearch, Log, "Switched to quantized index with existing codebook, re-indexing from DDC...");
		bIsSwitchingIndexType = false;

		// TriggerIndexing will use the quantized fast path (DDC codes) when available
		IndexAllAssets(/*bForceBuild=*/true);
	}
	else
	{
		// No codebook — need to train. Collect vectors from current index for training.
		if (!CurrentIndex || CurrentIndex->GetCount() == 0)
		{
			UE_LOGF(LogSemanticSearch, Warning, "SwitchToQuantizedIndex: No vectors available for training");
			bIsSwitchingIndexType = false;
			FHybridSearchIndex::Get().OnIndexChanged.Broadcast(false);
			return;
		}

		const int64 Count = CurrentIndex->GetCount();
		TArray<float> TrainingVectors;
		TrainingVectors.Reserve(Count * Dimension);
		TArray<int64> AllIDs;
		AllIDs.Reserve(Count);

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		TArray<FAssetData> AllAssets;
		AssetRegistry.GetAllAssets(AllAssets, /*bIncludeOnlyOnDiskAssets=*/true);

		for (const FAssetData& Asset : AllAssets)
		{
			if (Asset.IsRedirector() || !IsInIndexedFolder(Asset))
			{
				continue;
			}

			const int64 ID = GetAssetIndexID(Asset);
			if (!CurrentIndex->Contains(ID))
			{
				continue;
			}

			TArray<float> Embedding;
			if (CurrentIndex->TryGetEmbedding(ID, Embedding))
			{
				AllIDs.Add(ID);
				TrainingVectors.Append(Embedding);
			}
		}

		if (AllIDs.Num() == 0)
		{
			UE_LOGF(LogSemanticSearch, Warning, "SwitchToQuantizedIndex: Could not retrieve any vectors for training");
			bIsSwitchingIndexType = false;
			FHybridSearchIndex::Get().OnIndexChanged.Broadcast(false);
			return;
		}

		NewIndex = CreateVectorIndex(NewType, Dimension, Settings);

		UE_LOGF(LogSemanticSearch, Log, "Training quantized index (type=%d) with %d vectors (dim=%d)...",
			static_cast<uint8>(NewType), AllIDs.Num(), Dimension);

		FProgressNotificationHandle SwitchProgress = FSlateNotificationManager::Get().StartProgressNotification(
			NSLOCTEXT("SemanticSearch", "TrainingIndex", "Training quantized index..."), 0);

		// Train on background thread, then swap and re-index from DDC on game thread
		Async(EAsyncExecution::ThreadPool,
			[this, NewType, NewIndex, TrainingVectors = MoveTemp(TrainingVectors), NumVectors = AllIDs.Num(), SwitchProgress]() mutable
			{
				NewIndex->Train(TrainingVectors, NumVectors);

				auto* QuantizedIndex = static_cast<IQuantizedVectorIndex*>(NewIndex.Get());

				// Save codebook
				const FString CodebookPath = FHybridSearchIndex::GetCodebookPath(NewType);
				if (!CodebookPath.IsEmpty())
				{
					TArray<uint8> CodebookData = QuantizedIndex->SerializeCodebook();
					FString CodebookDir = FPaths::GetPath(CodebookPath);
					IFileManager::Get().MakeDirectory(*CodebookDir, /*bTree=*/true);
					if (FFileHelper::SaveArrayToFile(CodebookData, *CodebookPath))
					{
						UE_LOGF(LogSemanticSearch, Log, "Saved codebook to %ls", *CodebookPath);
					}
					else
					{
						UE_LOGF(LogSemanticSearch, Warning, "Failed to save codebook to %ls", *CodebookPath);
					}
				}

				// Finalize on game thread — swap index and re-index all assets from DDC
				AsyncTask(ENamedThreads::GameThread,
					[this, NewType, NewIndex = MoveTemp(NewIndex), NumVectors, SwitchProgress]() mutable
					{
						FHybridSearchIndex::Get().SetVectorIndex(NewIndex);

						USemanticSearchSettings* MutableSettings = GetMutableDefault<USemanticSearchSettings>();
						MutableSettings->IndexType = NewType;
						MutableSettings->SaveConfig();

						FSlateNotificationManager::Get().CancelProgressNotification(SwitchProgress);
						bIsSwitchingIndexType = false;

						UE_LOGF(LogSemanticSearch, Log, "Quantized index trained, re-indexing %d assets from DDC...", NumVectors);

						IndexAllAssets(/*bForceBuild=*/true);
					});
			});
	}
}

void FSemanticSearchModule::IndexAllAssets(bool bForceBuild)
{
	ResetProgressState();
	FHybridSearchIndex::Get().ResetBM25AndFailedState();

	if (bForceBuild)
	{
		// Clear cached build tasks so fresh DDC lookups are triggered
		FAssetProcessorManager::Get().ClearBuildCache();

		// Clear and recreate the vector index so count drops to 0 and rebuilds
		FHybridSearchIndex& Index = FHybridSearchIndex::Get();
		TSharedPtr<IVectorIndex> CurrentIndex = Index.GetVectorIndex();
		if (CurrentIndex)
		{
			const int32 Dimension = CurrentIndex->GetDimension();
			const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
			const ESemanticSearchIndexType Type = Settings ? Settings->IndexType : ESemanticSearchIndexType::Flat;

			// Try to reload trained codebook for PQ types
			TSharedPtr<IVectorIndex> NewIndex;
			const FString CodebookPath = FHybridSearchIndex::GetCodebookPath(Type);
			if (!CodebookPath.IsEmpty())
			{
				TArray<uint8> CodebookData;
				if (FFileHelper::LoadFileToArray(CodebookData, *CodebookPath))
				{
					NewIndex = DeserializeCodebook(Type, CodebookData, Dimension);
				}
			}
			if (!NewIndex)
			{
				NewIndex = CreateVectorIndex(Type, Dimension, Settings);
			}
			Index.SetVectorIndex(NewIndex);
		}
	}

	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	TArray<FAssetData> AllAssets;
	AssetRegistry.GetAllAssets(AllAssets, /*bIncludeOnlyOnDiskAssets=*/true);

	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	const bool bBuildOnMiss = bForceBuild || (Settings && Settings->bBuildUncachedOnStartup);

	for (const FAssetData& Asset : AllAssets)
	{
		if (Asset.IsRedirector() || !IsInIndexedFolder(Asset))
		{
			continue;
		}
		TriggerIndexing(Asset, bBuildOnMiss);
	}
}

void FSemanticSearchModule::RetrainIndex()
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	if (!Settings || Settings->IndexType == ESemanticSearchIndexType::Flat)
	{
		UE_LOGF(LogSemanticSearch, Warning, "RetrainIndex: Current index is Flat, nothing to retrain");
		return;
	}

	if (bIsSwitchingIndexType)
	{
		UE_LOGF(LogSemanticSearch, Warning, "RetrainIndex: Already switching/retraining, ignoring request");
		return;
	}

	bIsSwitchingIndexType = true;
	SwitchToQuantizedIndex(Settings->IndexType, /*bForceTrain=*/true);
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
		UE_LOGF(LogSemanticSearch, Log, "Saved index to %ls (vector: %lld, BM25: %lld, hashes: %d)",
			*IndexPath, VectorCount, BM25Count, PackageHashes.Num());
	}
	else
	{
		UE_LOGF(LogSemanticSearch, Warning, "Failed to save index to %ls", *IndexPath);
	}
}

}
