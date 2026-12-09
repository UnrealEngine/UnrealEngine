// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FaissIndexUtils.h"

#include "HAL/UnrealMemory.h"

THIRD_PARTY_INCLUDES_START
#include "faiss/IndexFlatCodes.h"
#include "faiss/impl/IDSelector.h"
THIRD_PARTY_INCLUDES_END

namespace UE::SemanticSearch::Private
{

void RemoveFromFlatCodesIndex(faiss::IndexIDMap2& IndexWithIDs, TConstArrayView<int64> IDs)
{
	if (IDs.IsEmpty())
	{
		return;
	}

	static_assert(sizeof(faiss::idx_t) == sizeof(int64), "FAISS idx_t size mismatch");
	faiss::IndexFlatCodes* CodesIndex = static_cast<faiss::IndexFlatCodes*>(IndexWithIDs.index);
	if (!CodesIndex->codes.is_owned)
	{
		faiss::IDSelectorBatch Selector(IDs.Num(), reinterpret_cast<const faiss::idx_t*>(IDs.GetData()));
		IndexWithIDs.remove_ids(Selector);
		return;
	}

	const int64 CodeSize = CodesIndex->code_size;
	uint8* Codes = CodesIndex->codes.data();
	int64 Count = IndexWithIDs.ntotal;
	for (int64 ID : IDs)
	{
		auto It = IndexWithIDs.rev_map.find(static_cast<faiss::idx_t>(ID));
		if (It == IndexWithIDs.rev_map.end())
		{
			continue;
		}

		const int64 Position = It->second;
		const int64 LastPosition = Count - 1;
		IndexWithIDs.rev_map.erase(It);
		if (Position != LastPosition)
		{
			FMemory::Memcpy(Codes + Position * CodeSize, Codes + LastPosition * CodeSize, CodeSize);
			const faiss::idx_t MovedID = IndexWithIDs.id_map[LastPosition];
			IndexWithIDs.id_map[Position] = MovedID;
			IndexWithIDs.rev_map[MovedID] = Position;
		}
		IndexWithIDs.id_map.pop_back();
		--Count;
	}

	CodesIndex->codes.resize(size_t(Count) * CodeSize);
	CodesIndex->ntotal = Count;
	IndexWithIDs.ntotal = Count;
}

} // namespace UE::SemanticSearch::Private
