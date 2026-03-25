// Copyright Epic Games, Inc. All Rights Reserved.

#include "FlatVectorIndex.h"

THIRD_PARTY_INCLUDES_START
#include "faiss/index_io.h"
#include "faiss/impl/io.h"
THIRD_PARTY_INCLUDES_END

namespace UE::SemanticSearch
{

FFlatVectorIndex::FFlatVectorIndex(int32 InDimension)
	: Dimension(InDimension)
{
	faiss::IndexFlatL2* FlatIndex = new faiss::IndexFlatL2(Dimension);
	IndexWithIDs = new faiss::IndexIDMap(FlatIndex);
}

FFlatVectorIndex::FFlatVectorIndex(int32 InDimension, faiss::IndexIDMap* InIndex)
	: Dimension(InDimension)
	, IndexWithIDs(InIndex)
{
}

FFlatVectorIndex::~FFlatVectorIndex()
{
	delete IndexWithIDs;
}

void FFlatVectorIndex::Train(TConstArrayView<float> Vectors, int64 NumVectors)
{
	// Flat index does not need training.
	return;
}

void FFlatVectorIndex::Add(int64 ID, TConstArrayView<float> Vector)
{
	check(Vector.Num() == Dimension);
	faiss::idx_t FaissID = static_cast<faiss::idx_t>(ID);
	IndexWithIDs->add_with_ids(1, Vector.GetData(), &FaissID);
}

bool FFlatVectorIndex::Remove(int64 ID)
{
	faiss::idx_t FaissID = static_cast<faiss::idx_t>(ID);
	faiss::IDSelectorBatch Selector(1, &FaissID);
	return IndexWithIDs->remove_ids(Selector) > 0;
}

TArray<FSearchResult> FFlatVectorIndex::Search(TConstArrayView<float> QueryVector, int32 K, TConstArrayView<int64> IDFilter) const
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

int64 FFlatVectorIndex::GetCount() const
{
	return IndexWithIDs->ntotal;
}

TArray<uint8> FFlatVectorIndex::Serialize() const
{
	faiss::VectorIOWriter Writer;
	faiss::write_index(IndexWithIDs, &Writer);

	TArray<uint8> Result;
	Result.Append(
		reinterpret_cast<const uint8*>(Writer.data.data()),
		static_cast<int32>(Writer.data.size()));
	return Result;
}

TUniquePtr<FFlatVectorIndex> FFlatVectorIndex::Deserialize(TConstArrayView<uint8> Data, int32 ExpectedDimension)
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
	return TUniquePtr<FFlatVectorIndex>(new FFlatVectorIndex(ExpectedDimension, IDMapIndex));
}

} // namespace UE::SemanticSearch
