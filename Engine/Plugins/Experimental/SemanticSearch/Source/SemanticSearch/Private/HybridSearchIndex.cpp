// Copyright Epic Games, Inc. All Rights Reserved.

#include "HybridSearchIndex.h"

#include "AssetRegistry/AssetData.h"
#include "Hash/Blake3.h"
#include "Settings/SemanticSearchSettings.h"
#include "TextIndex/BM25Index.h"
#include "VectorIndex/FlatVectorIndex.h"
#include "VectorIndex/PQVectorIndex.h"

#include "Misc/ScopeRWLock.h"

namespace UE::SemanticSearch
{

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

	if (Settings && Settings->IndexType == ESemanticSearchIndexType::PQ)
	{
		VectorIndex = MakeShared<FPQVectorIndex>(EmbeddingDimension);
	}
	else
	{
		VectorIndex = MakeShared<FFlatVectorIndex>(EmbeddingDimension);
	}

	bInitialized = true;
}

TSharedPtr<IVectorIndex> FHybridSearchIndex::GetVectorIndex() const
{
	return VectorIndex;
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
	TConstArrayView<FString> Keywords,
	TConstArrayView<uint8> QuantizedCodes)
{
	const int64 ID = GetAssetIndexID(Asset);

	// Lazy-init vector index from embedding dimension
	if (Embedding.Num() > 0)
	{
		EnsureInitialized(Embedding.Num());
	}

	// Add to vector index — use pre-quantized path if available
	if (VectorIndex && VectorIndex->IsTrained() && Embedding.Num() > 0)
	{
		if (QuantizedCodes.Num() > 0 && VectorIndex->SupportsQuantization())
		{
			VectorIndex->AddQuantized(ID, QuantizedCodes);
		}
		else
		{
			VectorIndex->Add(ID, Embedding);
		}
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

void FHybridSearchIndex::Remove(const FAssetData& Asset)
{
	Remove(Asset.GetObjectPathString());
}

void FHybridSearchIndex::Remove(FStringView AssetPath)
{
	const int64 ID = GetAssetIndexID(AssetPath);

	if (VectorIndex)
	{
		VectorIndex->Remove(ID);
	}
	BM25Index->Remove(ID);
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

} // namespace UE::SemanticSearch
