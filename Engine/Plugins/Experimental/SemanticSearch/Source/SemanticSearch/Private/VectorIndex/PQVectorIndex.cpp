// Copyright Epic Games, Inc. All Rights Reserved.

#include "PQVectorIndex.h"

#include "Misc/ScopeRWLock.h"

THIRD_PARTY_INCLUDES_START
#include "faiss/index_io.h"
#include "faiss/impl/io.h"
THIRD_PARTY_INCLUDES_END

namespace UE::SemanticSearch
{

FPQVectorIndex::FPQVectorIndex(int32 InDimension, int32 InSubvectorSize, int32 InNBits)
	: Dimension(InDimension)
	, SubvectorSize(InSubvectorSize)
	, NumSubquantizers(InDimension / InSubvectorSize)
	, NBits(InNBits)
{
	check(Dimension % SubvectorSize == 0);
	faiss::IndexPQ* PQIndex = new faiss::IndexPQ(Dimension, NumSubquantizers, NBits);
	IndexWithIDs = new faiss::IndexIDMap(PQIndex);
}

FPQVectorIndex::FPQVectorIndex(int32 InDimension, int32 InSubvectorSize, int32 InNBits, faiss::IndexIDMap* InIndex)
	: Dimension(InDimension)
	, SubvectorSize(InSubvectorSize)
	, NumSubquantizers(InDimension / InSubvectorSize)
	, NBits(InNBits)
	, IndexWithIDs(InIndex)
{
}

FPQVectorIndex::~FPQVectorIndex()
{
	delete IndexWithIDs;
}

void FPQVectorIndex::Train(TConstArrayView<float> Vectors, int64 NumVectors)
{
	check(Vectors.Num() == NumVectors * Dimension);
	FWriteScopeLock WriteLock(IndexLock);
	IndexWithIDs->train(NumVectors, Vectors.GetData());
}

bool FPQVectorIndex::IsTrained() const
{
	return IndexWithIDs->is_trained;
}

void FPQVectorIndex::Add(TConstArrayView<int64> IDs, TConstArrayView<float> Vectors)
{
	check(IsTrained());
	const int64 Count = IDs.Num();
	check(Vectors.Num() == Count * Dimension);
	static_assert(sizeof(faiss::idx_t) == sizeof(int64), "FAISS idx_t size mismatch");
	FWriteScopeLock WriteLock(IndexLock);
	IndexWithIDs->add_with_ids(
		Count,
		Vectors.GetData(),
		reinterpret_cast<const faiss::idx_t*>(IDs.GetData()));
}

void FPQVectorIndex::Remove(TConstArrayView<int64> IDs)
{
	if (IDs.Num() == 0)
	{
		return;
	}
	static_assert(sizeof(faiss::idx_t) == sizeof(int64), "FAISS idx_t size mismatch");
	faiss::IDSelectorBatch Selector(IDs.Num(), reinterpret_cast<const faiss::idx_t*>(IDs.GetData()));
	FWriteScopeLock WriteLock(IndexLock);
	IndexWithIDs->remove_ids(Selector);
}

void FPQVectorIndex::AddQuantized(TConstArrayView<int64> IDs, TConstArrayView<uint8> Codes)
{
	check(IsTrained());
	const int64 Count = IDs.Num();
	faiss::IndexPQ* PQIndex = static_cast<faiss::IndexPQ*>(IndexWithIDs->index);
	const int64 CodeSize = PQIndex->pq.code_size;
	check(Codes.Num() == Count * CodeSize);

	FWriteScopeLock WriteLock(IndexLock);

	// Insert codes directly into the PQ index's internal storage
	PQIndex->codes.insert(PQIndex->codes.end(), Codes.GetData(), Codes.GetData() + Codes.Num());
	PQIndex->ntotal += Count;

	// Insert IDs into the IDMap
	static_assert(sizeof(faiss::idx_t) == sizeof(int64), "FAISS idx_t size mismatch");
	const faiss::idx_t* IDsPtr = reinterpret_cast<const faiss::idx_t*>(IDs.GetData());
	IndexWithIDs->id_map.insert(IndexWithIDs->id_map.end(), IDsPtr, IDsPtr + Count);
	IndexWithIDs->ntotal += Count;
}

TArray<FSearchResult> FPQVectorIndex::Search(TConstArrayView<float> QueryVector, int32 K, TConstArrayView<int64> IDFilter) const
{
	check(QueryVector.Num() == Dimension);

	TArray<float> Distances;
	TArray<faiss::idx_t> Labels;
	Distances.SetNumUninitialized(K);
	Labels.SetNumUninitialized(K);

	FReadScopeLock ReadLock(IndexLock);

	if (IDFilter.Num() > 0)
	{
		static_assert(sizeof(faiss::idx_t) == sizeof(int64), "FAISS idx_t size mismatch");
		faiss::IDSelectorBatch Selector(IDFilter.Num(), reinterpret_cast<const faiss::idx_t*>(IDFilter.GetData()));
		faiss::SearchParameters Params;
		Params.sel = &Selector;
		IndexWithIDs->search(1, QueryVector.GetData(), K, Distances.GetData(), Labels.GetData(), &Params);
	}
	else
	{
		IndexWithIDs->search(1, QueryVector.GetData(), K, Distances.GetData(), Labels.GetData());
	}

	TArray<FSearchResult> Results;
	Results.Reserve(K);
	for (int32 i = 0; i < K; ++i)
	{
		if (Labels[i] >= 0)
		{
			FSearchResult Result;
			Result.ID = static_cast<int64>(Labels[i]);
			Result.Distance = Distances[i];
			Results.Add(Result);
		}
	}
	return Results;
}

TArray<uint8> FPQVectorIndex::Quantize(TConstArrayView<float> Vectors, int64 NumVectors) const
{
	check(IsTrained());
	check(Vectors.Num() == NumVectors * Dimension);

	FReadScopeLock ReadLock(IndexLock);
	faiss::IndexPQ* PQIndex = static_cast<faiss::IndexPQ*>(IndexWithIDs->index);
	const int64 CodeSize = PQIndex->pq.code_size;

	TArray<uint8> Codes;
	Codes.SetNumUninitialized(NumVectors * CodeSize);
	PQIndex->pq.compute_codes(Vectors.GetData(), Codes.GetData(), NumVectors);
	return Codes;
}

int64 FPQVectorIndex::GetCount() const
{
	FReadScopeLock ReadLock(IndexLock);
	return IndexWithIDs->ntotal;
}

TArray<uint8> FPQVectorIndex::Serialize() const
{
	FReadScopeLock ReadLock(IndexLock);
	faiss::VectorIOWriter Writer;
	faiss::write_index(IndexWithIDs, &Writer);

	TArray<uint8> Result;
	Result.Append(
		reinterpret_cast<const uint8*>(Writer.data.data()),
		static_cast<int32>(Writer.data.size()));
	return Result;
}

TArray<uint8> FPQVectorIndex::SerializeCodebook() const
{
	check(IsTrained());
	FReadScopeLock ReadLock(IndexLock);
	faiss::IndexPQ* PQIndex = static_cast<faiss::IndexPQ*>(IndexWithIDs->index);

	faiss::VectorIOWriter Writer;
	faiss::write_ProductQuantizer(&PQIndex->pq, &Writer);

	TArray<uint8> Result;
	Result.Append(
		reinterpret_cast<const uint8*>(Writer.data.data()),
		static_cast<int32>(Writer.data.size()));
	return Result;
}

TUniquePtr<FPQVectorIndex> FPQVectorIndex::DeserializeCodebook(TConstArrayView<uint8> Data, int32 ExpectedDimension)
{
	faiss::VectorIOReader Reader;
	Reader.data.assign(Data.GetData(), Data.GetData() + Data.Num());

	faiss::ProductQuantizer* PQ = faiss::read_ProductQuantizer(&Reader);
	if (!PQ || static_cast<int32>(PQ->d) != ExpectedDimension)
	{
		delete PQ;
		return nullptr;
	}

	const int32 LoadedM = static_cast<int32>(PQ->M);
	const int32 LoadedNBits = static_cast<int32>(PQ->nbits);
	const int32 LoadedSubvectorSize = ExpectedDimension / LoadedM;

	faiss::IndexPQ* PQIndex = new faiss::IndexPQ(ExpectedDimension, LoadedM, LoadedNBits);
	PQIndex->pq = std::move(*PQ);
	PQIndex->is_trained = true;
	delete PQ;

	faiss::IndexIDMap* IDMapIndex = new faiss::IndexIDMap(PQIndex);
	return TUniquePtr<FPQVectorIndex>(new FPQVectorIndex(ExpectedDimension, LoadedSubvectorSize, LoadedNBits, IDMapIndex));
}

TUniquePtr<FPQVectorIndex> FPQVectorIndex::Deserialize(TConstArrayView<uint8> Data, int32 ExpectedDimension)
{
	faiss::VectorIOReader Reader;
	Reader.data.assign(Data.GetData(), Data.GetData() + Data.Num());

	faiss::Index* LoadedIndex = faiss::read_index(&Reader);
	if (!LoadedIndex || LoadedIndex->d != ExpectedDimension)
	{
		delete LoadedIndex;
		return nullptr;
	}

	faiss::IndexIDMap* IDMapIndex = static_cast<faiss::IndexIDMap*>(LoadedIndex);
	faiss::IndexPQ* PQIndex = static_cast<faiss::IndexPQ*>(IDMapIndex->index);
	const int32 LoadedM = static_cast<int32>(PQIndex->pq.M);
	const int32 LoadedNBits = static_cast<int32>(PQIndex->pq.nbits);
	const int32 LoadedSubvectorSize = ExpectedDimension / LoadedM;

	return TUniquePtr<FPQVectorIndex>(new FPQVectorIndex(ExpectedDimension, LoadedSubvectorSize, LoadedNBits, IDMapIndex));
}

} // namespace UE::SemanticSearch
