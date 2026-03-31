// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Misc/AssertionMacros.h"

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
 * All mutation methods are batch-oriented (take arrays). Non-virtual inline
 * helpers provide single-item convenience wrappers.
 *
 * Quantization methods (Quantize, AddQuantized) check(SupportsQuantization())
 * and will crash if called on an index that doesn't support it. Callers must
 * check SupportsQuantization() before calling.
 *
 * Concrete implementations:
 *   - FFlatVectorIndex: Exact brute-force search (IndexFlatL2). No training needed.
 *   - FPQVectorIndex: Product Quantization compressed search. Requires training.
 */
class IVectorIndex
{
public:
	virtual ~IVectorIndex() = default;

	// --- Virtual batch methods (implementations override these) ---

	/** Train the index on representative vectors. No-op for flat indices. */
	virtual void Train(TConstArrayView<float> Vectors, int64 NumVectors) = 0;

	/** Whether the index has been trained and is ready for Add/Search. */
	virtual bool IsTrained() const = 0;

	/** Add multiple vectors with corresponding IDs. Index must be trained first. */
	virtual void Add(TConstArrayView<int64> IDs, TConstArrayView<float> Vectors) = 0;

	/** Remove vectors by IDs. */
	virtual void Remove(TConstArrayView<int64> IDs) = 0;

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

	/** Whether this index supports quantization (Quantize/AddQuantized). */
	virtual bool SupportsQuantization() const { return false; }

	/**
	 * Quantize vectors into compressed form (e.g. PQ codes).
	 * check(SupportsQuantization()) — crashes if not supported.
	 */
	virtual TArray<uint8> Quantize(TConstArrayView<float> Vectors, int64 NumVectors) const
	{
		checkf(false, TEXT("Quantize called on index that does not support quantization"));
		return {};
	}

	TArray<uint8> Quantize(TConstArrayView<float> Vector) const
	{
		return Quantize(Vector, 1);
	}

	/**
	 * Add pre-quantized vectors directly, skipping encoding.
	 * check(SupportsQuantization()) — crashes if not supported.
	 */
	virtual void AddQuantized(TConstArrayView<int64> IDs, TConstArrayView<uint8> Codes)
	{
		checkf(false, TEXT("AddQuantized called on index that does not support quantization"));
	}

	// --- Inline single-item helpers ---

	void Add(int64 ID, TConstArrayView<float> Vector)
	{
		Add(TConstArrayView<int64>(&ID, 1), Vector);
	}

	void AddQuantized(int64 ID, TConstArrayView<uint8> Codes)
	{
		AddQuantized(TConstArrayView<int64>(&ID, 1), Codes);
	}

	bool Remove(int64 ID)
	{
		const int64 CountBefore = GetCount();
		Remove(TConstArrayView<int64>(&ID, 1));
		return GetCount() < CountBefore;
	}


	/** Returns true if a vector with the given ID exists in the index. */
	virtual bool Contains(int64 ID) const { return false; }

	/** Retrieve the embedding for a given ID. Returns false if not supported or ID not found. */
	virtual bool TryGetEmbedding(int64 ID, TArray<float>& OutEmbedding) const { return false; }
};

} // namespace UE::SemanticSearch
