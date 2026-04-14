// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Interfaces/IVectorIndex.h"
#include "IO/IoHash.h"
#include "Settings/SemanticSearchSettings.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "HAL/CriticalSection.h"
#include "Delegates/Delegate.h"

struct FAssetData;

namespace UE::SemanticSearch
{

struct FHybridSearchResult
{
	int64 ID = -1;
	float RRFScore = 0.0f;
	float VectorDistance = -1.0f;	// -1 if not in vector results
	float BM25Score = -1.0f;		// -1 if not in BM25 results
};

class FBM25Index;

DECLARE_MULTICAST_DELEGATE_OneParam(FOnIndexChanged, bool /*bSuccess*/);

/**
 * Singleton that owns all search indices (vector + BM25) and fuses results
 * using Reciprocal Rank Fusion (RRF).
 */
class FHybridSearchIndex
{
public:
	SEMANTICSEARCH_API static FHybridSearchIndex& Get();

	/** Get the vector index (may be null before first Add). */
	SEMANTICSEARCH_API TSharedPtr<IVectorIndex> GetVectorIndex() const;

	/** Replace the vector index. Used during index type switching. */
	SEMANTICSEARCH_API void SetVectorIndex(TSharedPtr<IVectorIndex> NewIndex);

	/** Create the vector index if not yet initialized. */
	void EnsureInitialized(int32 EmbeddingDimension);

	/**
	 * Main search entry point. Fuses vector + BM25 results via RRF.
	 * @param QueryText			Text query for BM25 search.
	 * @param QueryEmbedding	Embedding for vector search. Can be empty if not yet available.
	 * @param K					Number of results to return.
	 * @param IDFilter			If non-empty, only search among these IDs.
	 */
	SEMANTICSEARCH_API TArray<FHybridSearchResult> Search(
		FStringView QueryText,
		TConstArrayView<float> QueryEmbedding,
		int32 K,
		TConstArrayView<int64> IDFilter = {}) const;

	/** Add a single asset to both indices. Lazily creates vector index on first call. */
	SEMANTICSEARCH_API void Add(const FAssetData& Asset,
		TConstArrayView<float> Embedding, FStringView Caption, TConstArrayView<FString> Keywords);

	/**
	 * Add a single asset using only pre-quantized codes (no float embedding).
	 * The vector index must already be initialized and trained.
	 */
	SEMANTICSEARCH_API void AddQuantized(const FAssetData& Asset,
		TConstArrayView<uint8> QuantizedCodes, FStringView Caption, TConstArrayView<FString> Keywords);

	/** Remove a single asset from both indices. */
	SEMANTICSEARCH_API void Remove(const FAssetData& Asset);

	/** Remove by path string (for when the asset has already been deleted). */
	SEMANTICSEARCH_API void Remove(FStringView AssetPath);

	/** Remove by pre-computed ID. */
	SEMANTICSEARCH_API void Remove(int64 AssetID);

	/** Check if an asset is in the vector index. */
	SEMANTICSEARCH_API bool Contains(const FAssetData& Asset) const;

	/** Update an asset's ID after a rename. Re-keys vector data and swaps path tokens in BM25. */
	SEMANTICSEARCH_API bool Update(const FAssetData& NewAsset, FStringView OldAssetPath);

	/** Whether BM25 hybrid search is enabled (from settings). */
	bool IsHybridEnabled() const;

	/** Whether the vector index has been initialized. */
	bool IsInitialized() const { return bInitialized; }

	/** Access the BM25 index directly (e.g. for diagnostics). */
	FBM25Index& GetBM25Index();

	/** Reset BM25 and failed sets. Used when re-indexing all assets from scratch. */
	SEMANTICSEARCH_API void ResetBM25AndFailedState();

	/** Number of assets currently in the vector index. */
	SEMANTICSEARCH_API int32 GetIndexedCount() const;

	/** Record that an asset failed to index. */
	SEMANTICSEARCH_API void MarkFailed(int64 AssetID);

	/** Number of assets that failed to index. */
	SEMANTICSEARCH_API int32 GetFailedCount() const;

	/** Check if a specific asset is in the failed set. */
	SEMANTICSEARCH_API bool IsFailed(int64 AssetID) const;

	/**
	 * Save the full index (vector + BM25 + package hashes) to a file.
	 * @param FilePath		Destination file path.
	 * @param PackageHashes	Per-asset PackageSavedHash for staleness detection on next load.
	 */
	SEMANTICSEARCH_API bool SaveToFile(const FString& FilePath, TMap<int64, FIoHash>& PackageHashes) const;

	/**
	 * Load a previously saved index from a file. Replaces current index state.
	 * @param OutPackageHashes	Filled with per-asset PackageSavedHash from save time (for staleness checks).
	 */
	SEMANTICSEARCH_API bool LoadFromFile(const FString& FilePath, TMap<int64, FIoHash>& OutPackageHashes);

	/** Get the path to the shared codebook file for the given index type (in plugin Resources/). */
	SEMANTICSEARCH_API static FString GetCodebookPath(ESemanticSearchIndexType Type);

	/** Broadcast when the index changes (e.g. after switching type or retraining). */
	FOnIndexChanged OnIndexChanged;

private:
	FHybridSearchIndex();

	mutable FCriticalSection FailedLock;
	TSet<int64> FailedAssets;
	bool bInitialized = false;
	TSharedPtr<IVectorIndex> VectorIndex;
	TUniquePtr<FBM25Index> BM25Index;

	mutable FRWLock IndexLock;
};

/** Compute the stable int64 ID used for an asset in the indices. */
SEMANTICSEARCH_API int64 GetAssetIndexID(const FAssetData& Asset);
SEMANTICSEARCH_API int64 GetAssetIndexID(FStringView AssetPath);

} // namespace UE::SemanticSearch
