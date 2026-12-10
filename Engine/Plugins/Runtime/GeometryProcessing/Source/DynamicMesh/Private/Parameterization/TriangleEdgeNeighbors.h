// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "IndexTypes.h"

namespace UE::Geometry
{
/** For items that each belong to one group, stores the item indices in group order. */
struct FItemsByGroup
{
	/** A group's item indices are Items[GroupStarts[Group]] up to Items[GroupStarts[Group + 1]], in ascending order */
	TArray<int32> GroupStarts;
	TArray<int32> Items;

	int32 NumGroups() const
	{
		return GroupStarts.Num() - 1;
	}

	/** @return The item indices of the requested Group */
	TConstArrayView<int32> Get(int32 Group) const
	{
		return MakeArrayView(Items.GetData() + GroupStarts[Group], GroupStarts[Group + 1] - GroupStarts[Group]);
	}

	/** @param ItemGroups Group of each item, in [0, NumGroups) */
	void Build(TConstArrayView<int32> ItemGroups, int32 NumGroups);

	/** Same result as Build, run in parallel over chunks of items. Suits few groups. */
	void BuildChunked(TConstArrayView<int32> ItemGroups, int32 NumGroups);

	/** Same result as Build. Places items in parallel, then sorts each group. Suits many small groups. */
	void BuildManySmall(TConstArrayView<int32> ItemGroups, int32 NumGroups);
};

/**
 * Finds each triangle's neighbor across the edge from corner K to corner K+1, or INDEX_NONE.
 * Triangles are neighbors across an edge when they're the only two triangles with both of its corner IDs.
 * Triangles with a repeated corner ID have no neighbors.
 * @param TriangleCornerIDs ID of each triangle corner, in [0, NumIDs). Usually vertex or UV element IDs.
 */
TArray<FIndex3i> ComputeTriangleEdgeNeighbors(TConstArrayView<FIndex3i> TriangleCornerIDs, int32 NumIDs, bool bParallel);
} // namespace UE::Geometry
