// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"

THIRD_PARTY_INCLUDES_START
#include "faiss/IndexIDMap.h"
THIRD_PARTY_INCLUDES_END

namespace UE::SemanticSearch::Private
{

/**
 * Removes IDs from an IndexIDMap2 wrapping an IndexFlatCodes (Flat or PQ) in time proportional to the number removed.
 * IndexIDMap2::remove_ids compacts every code and rebuilds rev_map on each call, so replacing assets one at a time
 * is quadratic in the index size. Each removed slot takes the last entry instead, which changes positions but
 * not search results, since both indexes scan every entry.
 */
void RemoveFromFlatCodesIndex(faiss::IndexIDMap2& IndexWithIDs, TConstArrayView<int64> IDs);

} // namespace UE::SemanticSearch::Private
