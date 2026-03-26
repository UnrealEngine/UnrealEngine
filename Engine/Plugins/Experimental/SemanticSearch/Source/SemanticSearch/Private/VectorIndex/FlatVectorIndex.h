// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IVectorIndex.h"
#include "HAL/CriticalSection.h"
#include "Templates/UniquePtr.h"

THIRD_PARTY_INCLUDES_START
#include "faiss/IndexFlat.h"
#include "faiss/IndexIDMap.h"
THIRD_PARTY_INCLUDES_END

namespace UE::SemanticSearch
{

/**
 * Flat (brute-force) vector index using L2 distance.
 *
 * Stores raw vectors without compression. Exact search results.
 * No training required. Good for small datasets or ground-truth comparison.
 */
class FFlatVectorIndex : public IVectorIndex
{
public:
	explicit FFlatVectorIndex(int32 InDimension);
	virtual ~FFlatVectorIndex() override;

	FFlatVectorIndex(const FFlatVectorIndex&) = delete;
	FFlatVectorIndex& operator=(const FFlatVectorIndex&) = delete;

	// IVectorIndex batch overrides
	virtual void Train(TConstArrayView<float> Vectors, int64 NumVectors) override;
	virtual bool IsTrained() const override { return true; }
	virtual void Add(TConstArrayView<int64> IDs, TConstArrayView<float> Vectors) override;
	virtual void Remove(TConstArrayView<int64> IDs) override;
	virtual TArray<FSearchResult> Search(TConstArrayView<float> QueryVector, int32 K, TConstArrayView<int64> IDFilter = {}) const override;
	virtual int64 GetCount() const override;
	virtual int32 GetDimension() const override { return Dimension; }
	virtual TArray<uint8> Serialize() const override;

	/** Deserialize a full flat index. */
	static TUniquePtr<FFlatVectorIndex> Deserialize(TConstArrayView<uint8> Data, int32 ExpectedDimension);

private:
	FFlatVectorIndex(int32 InDimension, faiss::IndexIDMap* InIndex);

	int32 Dimension;
	faiss::IndexIDMap* IndexWithIDs = nullptr;
	mutable FRWLock IndexLock;
};

} // namespace UE::SemanticSearch
