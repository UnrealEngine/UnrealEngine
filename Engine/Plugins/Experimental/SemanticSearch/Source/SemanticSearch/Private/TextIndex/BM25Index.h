// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Serialization/Archive.h"

namespace UE::SemanticSearch
{

struct FBM25Result
{
	int64 ID = -1;
	float Score = 0.0f;
};

/**
 * Memory-efficient BM25 inverted index for text search over asset captions,
 * keywords, and paths.
 */
class FBM25Index
{
public:
	FBM25Index() = default;

	/** Add a document to the index. Tokenizes path, caption, and keywords. */
	void Add(int64 ID, FStringView AssetPath, FStringView Caption, TConstArrayView<FString> Keywords);

	/** Remove a document from the index. */
	void Remove(int64 ID);

	/** Batch remove multiple documents. Single sweep through affected posting lists. */
	void Remove(TConstArrayView<int64> IDs);

	/** Batch add multiple documents. Groups posting list insertions for efficiency. */
	void Add(TConstArrayView<int64> IDs, TConstArrayView<FString> Paths,
		TConstArrayView<FString> Captions, const TArray<TArray<FString>>& AllKeywords);

	/** Search for documents matching the query. Returns top K results sorted by score descending. */
	TArray<FBM25Result> Search(FStringView Query, int32 K, TConstArrayView<int64> IDFilter = {}) const;

	/** Remove all documents from the index. */
	void Clear();

	/** Number of documents in the index. */
	int64 GetCount() const;

	/** Check if a document is already indexed. */
	bool Contains(int64 ID) const;

	/** Update a document's path tokens without touching caption/keyword tokens. */
	bool Update(int64 ID, FStringView OldPath, FStringView NewPath);

	/** Serialize the index to an archive. */
	void Serialize(FArchive& Ar);

	/** Deserialize a BM25 index from an archive. Returns null on version mismatch or corrupt data. */
	static TUniquePtr<FBM25Index> Deserialize(FArchive& Ar);

	/** Estimate the memory footprint of this index in bytes. */
	int64 EstimateMemoryBytes() const;

private:
	struct FPostingEntry
	{
		int64 DocID;
		uint8 TermFreq;  // capped at 255

		friend FArchive& operator<<(FArchive& Ar, FPostingEntry& Entry)
		{
			return Ar << Entry.DocID << Entry.TermFreq;
		}
	};

	/** Score a single document against query tokens. */
	float ScoreDocument(int64 DocID, TConstArrayView<uint32> QueryTokenHashes) const;

	static constexpr float K1 = 1.5f;
	static constexpr float B = 0.75f;

	// Inverted index: token hash → posting list
	TMap<uint32, TArray<FPostingEntry>> PostingLists;

	// Per-document: doc length (token count)
	TMap<int64, uint16> DocLengths;

	// Per-document: which token hashes it contains (for removal)
	TMap<int64, TArray<uint32>> DocTokens;

	// Global stats
	int64 TotalTokenCount = 0;

};

} // namespace UE::SemanticSearch
