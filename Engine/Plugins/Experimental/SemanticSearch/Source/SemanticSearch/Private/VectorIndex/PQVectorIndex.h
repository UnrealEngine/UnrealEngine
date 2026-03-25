// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IVectorIndex.h"
#include "Templates/UniquePtr.h"

THIRD_PARTY_INCLUDES_START
#include "faiss/IndexPQ.h"
#include "faiss/IndexIDMap.h"
THIRD_PARTY_INCLUDES_END

namespace UE::SemanticSearch
{

/**
 * Product Quantization vector index.
 *
 * Compresses each vector into M bytes (with nbits=8), giving ~32x compression
 * for 768-dim vectors (3072 bytes -> 96 bytes). Must be trained before use.
 */
class FPQVectorIndex : public IVectorIndex
{
public:
	FPQVectorIndex(int32 InDimension, int32 InM = 96, int32 InNBits = 8);
	virtual ~FPQVectorIndex() override;

	FPQVectorIndex(const FPQVectorIndex&) = delete;
	FPQVectorIndex& operator=(const FPQVectorIndex&) = delete;

	// IVectorIndex
	virtual void Train(TConstArrayView<float> Vectors, int64 NumVectors) override;
	virtual bool IsTrained() const override;
	virtual void Add(int64 ID, TConstArrayView<float> Vector) override;
	virtual bool Remove(int64 ID) override;
	virtual TArray<FSearchResult> Search(TConstArrayView<float> QueryVector, int32 K, TConstArrayView<int64> IDFilter = {}) const override;
	virtual int64 GetCount() const override;
	virtual int32 GetDimension() const override { return Dimension; }
	virtual TArray<uint8> Serialize() const override;
	virtual TArray<uint8> Quantize(TConstArrayView<float> Vector) const override;
	virtual bool SupportsQuantization() const override { return true; }

	/** Batch add multiple vectors with corresponding IDs. */
	void AddVectors(TConstArrayView<int64> IDs, TConstArrayView<float> Vectors);

	/** Batch quantize vectors without adding them. Returns NumVectors * M bytes. */
	TArray<uint8> QuantizeBatch(TConstArrayView<float> Vectors, int64 NumVectors) const;

	int32 GetM() const { return M; }
	int32 GetNBits() const { return NBits; }

	/** Serialize just the PQ codebook (centroids, M, nbits). */
	TArray<uint8> SerializeCodebook() const;

	/** Create a trained empty index from a serialized codebook. */
	static TUniquePtr<FPQVectorIndex> DeserializeCodebook(TConstArrayView<uint8> Data, int32 ExpectedDimension);

	/** Deserialize a full index. */
	static TUniquePtr<FPQVectorIndex> Deserialize(TConstArrayView<uint8> Data, int32 ExpectedDimension);

private:
	FPQVectorIndex(int32 InDimension, int32 InM, int32 InNBits, faiss::IndexIDMap* InIndex);

	int32 Dimension;
	int32 M;
	int32 NBits;
	faiss::IndexIDMap* IndexWithIDs = nullptr;
};

} // namespace UE::SemanticSearch
