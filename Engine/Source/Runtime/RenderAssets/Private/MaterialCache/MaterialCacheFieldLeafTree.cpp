// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCache/MaterialCacheFieldLeafTree.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldEncoding.h"

static void DecodeLeafTreeSlot(TConstArrayView<FUintVector4> Slots, int32 Index, const FMaterialCacheFieldLeafTreeRegion& Region, TArray<FMaterialCacheFieldLeafTreeLeaf>& OutLeaves)
{
	if (!Slots.IsValidIndex(Index + 1))
	{
		return;
	}

	const FUintVector4& Lo = Slots[Index];
	const FUintVector4& Hi = Slots[Index + 1];
	const int32 Base = static_cast<int32>(Lo.X / MATERIAL_CACHE_FIELD_LEAF_UINT4S);

	switch (Lo.Y & MATERIAL_CACHE_FIELD_LEAF_KIND_MASK)
	{
		default:
			break;
		case MATERIAL_CACHE_FIELD_LEAF_KIND_EMPTY:
			return;
		case MATERIAL_CACHE_FIELD_LEAF_KIND_COARSE:
		{
			FMaterialCacheFieldLeafTreeLeaf& Leaf = OutLeaves.AddDefaulted_GetRef();
			Leaf.Depth  = Region.Depth;
			Leaf.Cell   = Region.Cell;
			Leaf.Record = Base;
			return;
		}
		case MATERIAL_CACHE_FIELD_LEAF_KIND_EXTENSION:
		{
			for (int32 Octant = 0; Octant < GMaterialCacheFieldLeafTreeOctants; ++Octant)
			{
				DecodeLeafTreeSlot(Slots, static_cast<int32>(Lo.X) + Octant * MATERIAL_CACHE_FIELD_LEAF_UINT4S, UE::MaterialCacheField::LeafTreeChildOf(Region, Octant), OutLeaves);
			}
			return;
		}
	}

	const uint32 Words[MATERIAL_CACHE_FIELD_LEAF_NODE_WORDS] = { Lo.Z, Lo.W, Hi.X, Hi.Y, Hi.Z, Hi.W };

	// Same breadth first order as the bake
	TArray<FMaterialCacheFieldLeafTreeRegion, TInlineAllocator<MATERIAL_CACHE_FIELD_LEAF_SLOT_NODES>> Queue;
	Queue.Add(Region);

	int32 Record = Base;
	for (int32 i = 0; i < Queue.Num() && i < static_cast<int32>(MATERIAL_CACHE_FIELD_LEAF_SLOT_NODES); ++i)
	{
		const uint32 Node      = (Words[i / MATERIAL_CACHE_FIELD_LEAF_NODES_PER_WORD] >> ((i % MATERIAL_CACHE_FIELD_LEAF_NODES_PER_WORD) * MATERIAL_CACHE_FIELD_LEAF_NODE_BITS)) & MATERIAL_CACHE_FIELD_LEAF_NODE_MASK;
		const uint32 SplitMask = Node & MATERIAL_CACHE_FIELD_LEAF_OCTANT_MASK;
		const uint32 LeafMask  = Node >> MATERIAL_CACHE_FIELD_LEAF_OCTANT_BITS;

		for (int32 Octant = 0; Octant < GMaterialCacheFieldLeafTreeOctants; ++Octant)
		{
			const FMaterialCacheFieldLeafTreeRegion Child = UE::MaterialCacheField::LeafTreeChildOf(Queue[i], Octant);

			if (LeafMask & (1u << Octant))
			{
				FMaterialCacheFieldLeafTreeLeaf& Leaf = OutLeaves.AddDefaulted_GetRef();
				Leaf.Depth  = Child.Depth;
				Leaf.Cell   = Child.Cell;
				Leaf.Record = Record++;
			}
			else if (SplitMask & (1u << Octant))
			{
				Queue.Add(Child);
			}
		}
	}
}

void DecodeMaterialCacheFieldLeafTreeCell(TConstArrayView<FUintVector4> Slots, int32 Cell, TArray<FMaterialCacheFieldLeafTreeLeaf>& OutLeaves)
{
	OutLeaves.Reset();

	DecodeLeafTreeSlot(Slots, Cell * MATERIAL_CACHE_FIELD_LEAF_UINT4S, FMaterialCacheFieldLeafTreeRegion(), OutLeaves);
}
