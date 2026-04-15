// Copyright Epic Games, Inc. All Rights Reserved.

#include "HybridSearchIndex.h"

#include "SemanticSearchModule.h"
#include "AssetRegistry/AssetData.h"
#include "Hash/Blake3.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeRWLock.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Interfaces/IQuantizedVectorIndex.h"
#include "Settings/SemanticSearchSettings.h"
#include "TextIndex/BM25Index.h"
#include "VectorIndex/VectorIndexFactory.h"

namespace UE::SemanticSearch
{

struct FHybridIndexHeader
{
	static constexpr uint32 Magic = 0x48594258;   // "HYBX"
	static constexpr uint32 Version = 1;
};

FHybridSearchIndex& FHybridSearchIndex::Get()
{
	static FHybridSearchIndex Instance;
	return Instance;
}

FHybridSearchIndex::FHybridSearchIndex()
	: BM25Index(MakeUnique<FBM25Index>())
{
}

void FHybridSearchIndex::EnsureInitialized(int32 EmbeddingDimension)
{

	if (bInitialized)
	{
		return;
	}

	FWriteScopeLock WriteLock(IndexLock);
	if (bInitialized)
	{
		return;
	}

	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();

	ESemanticSearchIndexType Type = Settings ? Settings->IndexType : ESemanticSearchIndexType::Flat;
	const FString CodebookPath = GetCodebookPath(Type);

	if (!CodebookPath.IsEmpty())
	{
		TArray<uint8> CodebookData;
		if (FFileHelper::LoadFileToArray(CodebookData, *CodebookPath))
		{
			VectorIndex = DeserializeCodebook(Type, CodebookData, EmbeddingDimension);
			if (VectorIndex)
			{
				UE_LOGF(LogSemanticSearch, Log, "Loaded codebook from %ls", *CodebookPath);
				bInitialized = true;
				return;
			}
		}
	}

	UE_LOGF(LogSemanticSearch, Warning, "No codebook found, creating flat index");
	Type = ESemanticSearchIndexType::Flat;
	VectorIndex = CreateVectorIndex(Type, EmbeddingDimension, Settings);
	USemanticSearchSettings* MutableSettings = GetMutableDefault<USemanticSearchSettings>();
	MutableSettings->IndexType = Type;
	MutableSettings->SaveConfig();
	bInitialized = true;
}

TSharedPtr<IVectorIndex> FHybridSearchIndex::GetVectorIndex() const
{
	return VectorIndex;
}

void FHybridSearchIndex::SetVectorIndex(TSharedPtr<IVectorIndex> NewIndex)
{
	FWriteScopeLock WriteLock(IndexLock);
	VectorIndex = MoveTemp(NewIndex);
	if (VectorIndex)
	{
		bInitialized = true;
	}
}

bool FHybridSearchIndex::IsHybridEnabled() const
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	return Settings && Settings->bEnableHybridSearch;
}

FBM25Index& FHybridSearchIndex::GetBM25Index()
{
	return *BM25Index;
}

void FHybridSearchIndex::ResetBM25AndFailedState()
{
	BM25Index->Clear();
	FScopeLock Lock(&FailedLock);
	FailedAssets.Empty();
}

int32 FHybridSearchIndex::GetIndexedCount() const
{
	return VectorIndex ? static_cast<int32>(VectorIndex->GetCount()) : 0;
}

void FHybridSearchIndex::MarkFailed(int64 AssetID)
{
	FScopeLock Lock(&FailedLock);
	FailedAssets.Add(AssetID);
}

int32 FHybridSearchIndex::GetFailedCount() const
{
	FScopeLock Lock(&FailedLock);
	return FailedAssets.Num();
}

bool FHybridSearchIndex::IsFailed(int64 AssetID) const
{
	FScopeLock Lock(&FailedLock);
	return FailedAssets.Contains(AssetID);
}

int64 GetAssetIndexID(FStringView AssetPath)
{
	FBlake3 Hasher;
	Hasher.Update(AssetPath.GetData(), AssetPath.Len() * sizeof(TCHAR));
	FBlake3Hash Hash = Hasher.Finalize();
	int64 Result;
	FMemory::Memcpy(&Result, Hash.GetBytes(), sizeof(int64));
	// Ensure non-negative (FAISS uses -1 as sentinel)
	return Result & 0x7FFFFFFFFFFFFFFF;
}

int64 GetAssetIndexID(const FAssetData& Asset)
{
	return GetAssetIndexID(Asset.GetObjectPathString());
}

void FHybridSearchIndex::Add(
	const FAssetData& Asset,
	TConstArrayView<float> Embedding,
	FStringView Caption,
	TConstArrayView<FString> Keywords)
{
	const int64 ID = GetAssetIndexID(Asset);

	// Lazy-init vector index from embedding dimension
	if (Embedding.Num() > 0)
	{
		EnsureInitialized(Embedding.Num());
	}

	// Add to vector index
	if (VectorIndex && Embedding.Num() > 0)
	{
		VectorIndex->Add(ID, Embedding);
	}

	// Add to BM25 index
	if (IsHybridEnabled())
	{
		BM25Index->Add(ID, Asset.GetObjectPathString(), Caption, Keywords);
	}

	// Clear any previous failure now that this asset indexed successfully
	{
		FScopeLock Lock(&FailedLock);
		FailedAssets.Remove(ID);
	}
}

void FHybridSearchIndex::AddQuantized(
	const FAssetData& Asset,
	TConstArrayView<uint8> QuantizedCodes,
	FStringView Caption,
	TConstArrayView<FString> Keywords)
{
	check(VectorIndex && VectorIndex->SupportsQuantization() && VectorIndex->IsTrained());
	const int64 ID = GetAssetIndexID(Asset);

	static_cast<IQuantizedVectorIndex*>(VectorIndex.Get())->AddQuantized(ID, QuantizedCodes);

	if (IsHybridEnabled())
	{
		BM25Index->Add(ID, Asset.GetObjectPathString(), Caption, Keywords);
	}

	{
		FScopeLock Lock(&FailedLock);
		FailedAssets.Remove(ID);
	}
}

void FHybridSearchIndex::Remove(const FAssetData& Asset)
{
	Remove(Asset.GetObjectPathString());
}

void FHybridSearchIndex::Remove(FStringView AssetPath)
{
	Remove(GetAssetIndexID(AssetPath));
}

void FHybridSearchIndex::Remove(int64 AssetID)
{
	if (VectorIndex)
	{
		VectorIndex->Remove(AssetID);
	}
	BM25Index->Remove(AssetID);
}

bool FHybridSearchIndex::Contains(const FAssetData& Asset) const
{
	const int64 ID = GetAssetIndexID(Asset);
	const bool bInVector = VectorIndex && VectorIndex->Contains(ID);

	if (!IsHybridEnabled())
	{
		return bInVector;
	}

	return bInVector && BM25Index->Contains(ID);
}

bool FHybridSearchIndex::Update(const FAssetData& NewAsset, FStringView OldAssetPath)
{
	const int64 OldID = GetAssetIndexID(OldAssetPath);
	const int64 NewID = GetAssetIndexID(NewAsset);

	bool bUpdated = false;

	if (VectorIndex)
	{
		bUpdated = VectorIndex->Update(OldID, NewID);
	}

	if (IsHybridEnabled())
	{
		BM25Index->Update(OldID, OldAssetPath, NewAsset.GetObjectPathString());
	}

	return bUpdated;
}

TArray<FHybridSearchResult> FHybridSearchIndex::Search(
	FStringView QueryText,
	TConstArrayView<float> QueryEmbedding,
	int32 K,
	TConstArrayView<int64> IDFilter) const
{
	const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
	const int32 RRFk = Settings ? Settings->RRFConstant : 60;
	const int32 Oversample = Settings ? Settings->RRFOversample : 3;

	// Fetch more candidates than K from each source for better fusion
	const int32 FetchK = K * Oversample;

	// Vector search
	TArray<FSearchResult> VectorResults;
	if (VectorIndex && QueryEmbedding.Num() > 0)
	{
		VectorResults = VectorIndex->Search(QueryEmbedding, FetchK, IDFilter);
	}

	// BM25 search
	TArray<FBM25Result> TextResults;
	if (IsHybridEnabled() && QueryText.Len() > 0)
	{
		TextResults = BM25Index->Search(QueryText, FetchK, IDFilter);
	}

	// If only one source has results, convert directly
	if (VectorResults.Num() == 0 && TextResults.Num() == 0)
	{
		return {};
	}

	if (TextResults.Num() == 0)
	{
		// Vector only
		TArray<FHybridSearchResult> Results;
		Results.Reserve(FMath::Min(K, VectorResults.Num()));
		for (int32 i = 0; i < VectorResults.Num() && i < K; ++i)
		{
			FHybridSearchResult R;
			R.ID = VectorResults[i].ID;
			R.VectorDistance = VectorResults[i].Distance;
			R.RRFScore = 1.0f / (RRFk + i + 1);
			Results.Add(R);
		}
		return Results;
	}

	if (VectorResults.Num() == 0)
	{
		// BM25 only
		TArray<FHybridSearchResult> Results;
		Results.Reserve(FMath::Min(K, TextResults.Num()));
		for (int32 i = 0; i < TextResults.Num() && i < K; ++i)
		{
			FHybridSearchResult R;
			R.ID = TextResults[i].ID;
			R.BM25Score = TextResults[i].Score;
			R.RRFScore = 1.0f / (RRFk + i + 1);
			Results.Add(R);
		}
		return Results;
	}

	// RRF fusion: combine ranks from both lists
	TMap<int64, FHybridSearchResult> Merged;
	Merged.Reserve(FMath::Max(VectorResults.Num(), TextResults.Num()));

	for (int32 i = 0; i < VectorResults.Num(); ++i)
	{
		FHybridSearchResult& R = Merged.FindOrAdd(VectorResults[i].ID);
		R.ID = VectorResults[i].ID;
		R.VectorDistance = VectorResults[i].Distance;
		R.RRFScore += 1.0f / (RRFk + i + 1);
	}

	for (int32 i = 0; i < TextResults.Num(); ++i)
	{
		FHybridSearchResult& R = Merged.FindOrAdd(TextResults[i].ID);
		R.ID = TextResults[i].ID;
		R.BM25Score = TextResults[i].Score;
		R.RRFScore += 1.0f / (RRFk + i + 1);
	}

	TArray<FHybridSearchResult> Results;
	Merged.GenerateValueArray(Results);
	Results.Sort([](const FHybridSearchResult& R1, const FHybridSearchResult& R2)
	{
		return R1.RRFScore > R2.RRFScore;
	});

	if (Results.Num() > K)
	{
		Results.SetNum(K);
	}

	return Results;
}

FString FHybridSearchIndex::GetCodebookPath(ESemanticSearchIndexType Type)
{
	const FString Filename = GetCodebookFilename(Type);
	if (Filename.IsEmpty())
	{
		return FString();
	}

	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("SemanticSearch"));
	if (Plugin.IsValid())
	{
		return Plugin->GetBaseDir() / TEXT("Resources") / Filename;
	}
	// Fallback: hardcoded relative to plugin base dir
	return FPaths::EnginePluginsDir() / TEXT("Experimental") / TEXT("SemanticSearch") / TEXT("Resources") / Filename;
}

bool FHybridSearchIndex::SaveToFile(const FString& FilePath, TMap<int64, FIoHash>& PackageHashes) const
{
	FReadScopeLock ReadLock(IndexLock);

	TArray<uint8> FileData;
	FMemoryWriter Ar(FileData);

	uint32 WriteMagic = FHybridIndexHeader::Magic;
	uint32 WriteVersion = FHybridIndexHeader::Version;
	Ar << WriteMagic << WriteVersion;

	bool bWriteInitialized = bInitialized;
	Ar << bWriteInitialized;

	// Vector index type + codebook hash
	{
		const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
		uint8 IndexType = (bInitialized && VectorIndex && Settings)
			? static_cast<uint8>(Settings->IndexType)
			: static_cast<uint8>(ESemanticSearchIndexType::Flat);
		Ar << IndexType;

		FIoHash CodebookHash;
		if (bInitialized && VectorIndex && VectorIndex->SupportsQuantization() && VectorIndex->IsTrained())
		{
			CodebookHash = static_cast<IQuantizedVectorIndex*>(VectorIndex.Get())->GetCodebookHash();
		}
		Ar << CodebookHash;
	}

	if (bInitialized && VectorIndex)
	{
		int32 VectorDim = VectorIndex->GetDimension();
		TArray<uint8> VectorData = VectorIndex->Serialize();
		Ar << VectorDim;
		Ar << VectorData;
	}
	else
	{
		int32 VectorDim = 0;
		TArray<uint8> VectorData;
		Ar << VectorDim;
		Ar << VectorData;
	}

	// BM25 index
	BM25Index->Serialize(Ar);

	// Staleness manifest
	Ar << PackageHashes;

	// Ensure directory exists
	FString Directory = FPaths::GetPath(FilePath);
	IFileManager::Get().MakeDirectory(*Directory, /*bTree=*/true);

	return FFileHelper::SaveArrayToFile(FileData, *FilePath);
}

bool FHybridSearchIndex::LoadFromFile(const FString& FilePath, TMap<int64, FIoHash>& OutPackageHashes)
{
	TArray<uint8> FileData;
	if (!FFileHelper::LoadFileToArray(FileData, *FilePath))
	{
		return false;
	}

	FMemoryReader Ar(FileData);

	uint32 Magic = 0;
	uint32 Version = 0;
	Ar << Magic << Version;
	if (Magic != FHybridIndexHeader::Magic || Version != FHybridIndexHeader::Version)
	{
		return false;
	}

	// Deserialize into temporaries — only swap into members on full success
	bool LoadedInitialized = false;
	Ar << LoadedInitialized;

	uint8 IndexType = 0;
	Ar << IndexType;

	FIoHash SavedCodebookHash;
	Ar << SavedCodebookHash;

	int32 VectorDim = 0;
	TArray<uint8> VectorData;
	Ar << VectorDim;
	Ar << VectorData;

	if (Ar.IsError())
	{
		return false;
	}

	TSharedPtr<IVectorIndex> LoadedVectorIndex;
	if (LoadedInitialized && VectorDim > 0 && VectorData.Num() > 0)
	{
		const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
		const ESemanticSearchIndexType SavedType = static_cast<ESemanticSearchIndexType>(IndexType);
		const ESemanticSearchIndexType CurrentType = Settings ? Settings->IndexType : ESemanticSearchIndexType::Flat;

		if (SavedType != CurrentType)
		{
			UE_LOGF(LogSemanticSearch, Warning, "Saved index type (%d) does not match current settings (%d), discarding",
				IndexType, static_cast<uint8>(CurrentType));
			return false;
		}

		// Validate codebook hash for compressed index types
		if (SavedType != ESemanticSearchIndexType::Flat && SavedCodebookHash != FIoHash())
		{
			const FString CodebookPath = GetCodebookPath(SavedType);
			TArray<uint8> CodebookData;
			if (FFileHelper::LoadFileToArray(CodebookData, *CodebookPath))
			{
				TSharedPtr<IVectorIndex> TempIndex = DeserializeCodebook(SavedType, CodebookData, VectorDim);
				if (TempIndex && TempIndex->SupportsQuantization())
				{
					FIoHash CurrentCodebookHash = static_cast<IQuantizedVectorIndex*>(TempIndex.Get())->GetCodebookHash();
					if (SavedCodebookHash != CurrentCodebookHash)
					{
						UE_LOGF(LogSemanticSearch, Warning,
							"Saved index codebook hash does not match current codebook, discarding saved index");
						return false;
					}
				}
			}
		}

		LoadedVectorIndex = DeserializeVectorIndex(SavedType, VectorData, VectorDim);

		if (!LoadedVectorIndex)
		{
			return false;
		}
	}

	// BM25 index
	TUniquePtr<FBM25Index> LoadedBM25 = FBM25Index::Deserialize(Ar);
	if (!LoadedBM25)
	{
		return false;
	}

	// Staleness manifest
	TMap<int64, FIoHash> LoadedHashes;
	Ar << LoadedHashes;

	if (Ar.IsError())
	{
		return false;
	}

	// All deserialization succeeded — swap into members atomically
	FWriteScopeLock WriteLock(IndexLock);
	bInitialized = LoadedInitialized;
	VectorIndex = MoveTemp(LoadedVectorIndex);
	BM25Index = MoveTemp(LoadedBM25);
	OutPackageHashes = MoveTemp(LoadedHashes);

	return true;
}

} // namespace UE::SemanticSearch
