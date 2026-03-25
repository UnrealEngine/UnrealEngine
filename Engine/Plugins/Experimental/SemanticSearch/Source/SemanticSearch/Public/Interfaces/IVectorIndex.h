// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"

namespace UE::SemanticSearch
{

struct FSearchResult
{
	int64 ID = -1;
	float Distance = 0.0f;
};

/**
 * Abstract interface for vector similarity search indices.
 *
 * Concrete implementations include:
 *   - FFlatVectorIndex: Exact brute-force search (IndexFlatL2). No training needed.
 *   - FPQVectorIndex: Product Quantization compressed search. Requires training.
 */
class IVectorIndex
{
public:
	virtual ~IVectorIndex() = default;

	/** Train the index on representative vectors. No-op for flat indices. */
	virtual void Train(TConstArrayView<float> Vectors, int64 NumVectors) = 0;

	/** Whether the index has been trained and is ready for Add/Search. */
	virtual bool IsTrained() const = 0;

	/** Add a single vector with an external ID. Index must be trained first. */
	virtual void Add(int64 ID, TConstArrayView<float> Vector) = 0;

	/** Remove a vector by ID. Returns true if found and removed. */
	virtual bool Remove(int64 ID) = 0;

	/**
	 * Search for K nearest neighbors. Returns results sorted by ascending distance.
	 * @param IDFilter  If non-empty, only search among vectors with these IDs.
	 */
	virtual TArray<FSearchResult> Search(TConstArrayView<float> QueryVector, int32 K, TConstArrayView<int64> IDFilter = {}) const = 0;

	/** Number of vectors currently in the index. */
	virtual int64 GetCount() const = 0;

	/** Embedding dimension. */
	virtual int32 GetDimension() const = 0;

	/** Serialize the full index to a byte array. */
	virtual TArray<uint8> Serialize() const = 0;

	/** Quantize a vector into compressed form (e.g. PQ codes). Returns empty if not supported. */
	virtual TArray<uint8> Quantize(TConstArrayView<float> Vector) const { return {}; }

	/** Whether this index supports quantizing vectors into a compressed representation. */
	virtual bool SupportsQuantization() const { return false; }
};

} // namespace UE::SemanticSearch
