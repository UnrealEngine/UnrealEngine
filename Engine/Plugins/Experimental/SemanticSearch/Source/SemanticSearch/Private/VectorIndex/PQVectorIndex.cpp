// Copyright Epic Games, Inc. All Rights Reserved.

#include "PQVectorIndex.h"

THIRD_PARTY_INCLUDES_START
#include "faiss/index_io.h"
#include "faiss/impl/io.h"
THIRD_PARTY_INCLUDES_END

namespace UE::SemanticSearch
{

FPQVectorIndex::FPQVectorIndex(int32 InDimension, int32 InM, int32 InNBits)
	: Dimension(InDimension)
	, M(InM)
	, NBits(InNBits)
{
	check(Dimension % M == 0);
	faiss::IndexPQ* PQIndex = new faiss::IndexPQ(Dimension, M, NBits);
	IndexWithIDs = new faiss::IndexIDMap(PQIndex);
}

FPQVectorIndex::FPQVectorIndex(int32 InDimension, int32 InM, int32 InNBits, faiss::IndexIDMap* InIndex)
	: Dimension(InDimension)
	, M(InM)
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
	IndexWithIDs->train(NumVectors, Vectors.GetData());
}

bool FPQVectorIndex::IsTrained() const
{
	return IndexWithIDs->is_trained;
}

void FPQVectorIndex::Add(int64 ID, TConstArrayView<float> Vector)
{
	check(IsTrained());
	check(Vector.Num() == Dimension);
	faiss::idx_t FaissID = static_cast<faiss::idx_t>(ID);
	IndexWithIDs->add_with_ids(1, Vector.GetData(), &FaissID);
}

void FPQVectorIndex::AddVectors(TConstArrayView<int64> IDs, TConstArrayView<float> Vectors)
{
	check(IsTrained());
	const int64 Count = IDs.Num();
	check(Vectors.Num() == Count * Dimension);
	static_assert(sizeof(faiss::idx_t) == sizeof(int64), "FAISS idx_t size mismatch");
	IndexWithIDs->add_with_ids(
		Count,
		Vectors.GetData(),
		reinterpret_cast<const faiss::idx_t*>(IDs.GetData()));
}

bool FPQVectorIndex::Remove(int64 ID)
{
	faiss::idx_t FaissID = static_cast<faiss::idx_t>(ID);
	faiss::IDSelectorBatch Selector(1, &FaissID);
	return IndexWithIDs->remove_ids(Selector) > 0;
}

TArray<FSearchResult> FPQVectorIndex::Search(TConstArrayView<float> QueryVector, int32 K, TConstArrayView<int64> IDFilter) const
{
	check(QueryVector.Num() == Dimension);

	TArray<float> Distances;
	TArray<faiss::idx_t> Labels;
	Distances.SetNumUninitialized(K);
	Labels.SetNumUninitialized(K);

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

TArray<uint8> FPQVectorIndex::Quantize(TConstArrayView<float> Vector) const
{
	check(IsTrained());
	check(Vector.Num() == Dimension);

	faiss::IndexPQ* PQIndex = static_cast<faiss::IndexPQ*>(IndexWithIDs->index);
	const int64 CodeSize = PQIndex->pq.code_size;

	TArray<uint8> Codes;
	Codes.SetNumUninitialized(CodeSize);
	PQIndex->pq.compute_codes(Vector.GetData(), Codes.GetData(), 1);
	return Codes;
}

TArray<uint8> FPQVectorIndex::QuantizeBatch(TConstArrayView<float> Vectors, int64 NumVectors) const
{
	check(IsTrained());
	check(Vectors.Num() == NumVectors * Dimension);

	faiss::IndexPQ* PQIndex = static_cast<faiss::IndexPQ*>(IndexWithIDs->index);
	const int64 CodeSize = PQIndex->pq.code_size;

	TArray<uint8> Codes;
	Codes.SetNumUninitialized(NumVectors * CodeSize);
	PQIndex->pq.compute_codes(Vectors.GetData(), Codes.GetData(), NumVectors);
	return Codes;
}

int64 FPQVectorIndex::GetCount() const
{
	return IndexWithIDs->ntotal;
}

TArray<uint8> FPQVectorIndex::Serialize() const
{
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

	faiss::IndexPQ* PQIndex = new faiss::IndexPQ(ExpectedDimension, LoadedM, LoadedNBits);
	PQIndex->pq = std::move(*PQ);
	PQIndex->is_trained = true;
	delete PQ;

	faiss::IndexIDMap* IDMapIndex = new faiss::IndexIDMap(PQIndex);
	return TUniquePtr<FPQVectorIndex>(new FPQVectorIndex(ExpectedDimension, LoadedM, LoadedNBits, IDMapIndex));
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

	return TUniquePtr<FPQVectorIndex>(new FPQVectorIndex(ExpectedDimension, LoadedM, LoadedNBits, IDMapIndex));
}

} // namespace UE::SemanticSearch
