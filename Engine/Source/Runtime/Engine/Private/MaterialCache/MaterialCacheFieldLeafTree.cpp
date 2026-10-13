// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialCache/MaterialCacheFieldLeafTree.h"
#include "MaterialCache/MaterialCacheField.h"
#include "Containers/Map.h"
#include "Math/UnrealMathUtility.h"

static constexpr int32 GMaterialCacheFieldLeafTreeOctants = 8;
static constexpr int32 GMaterialCacheFieldLeafTreeKeyDepthShift = 56;
static constexpr int32 GMaterialCacheFieldLeafTreeKeyAxisBits = 18;
static constexpr uint32 GMaterialCacheFieldLeafTreeCornerBits = 16u;
static constexpr int32 GMaterialCacheFieldLeafTreeMaxExtensionLevels = 3;

struct FMaterialCacheFieldLeafTreeRegion
{
	/** Depth of the cell */
	int32 Depth = 0;

	/** Cell coordinate at Depth */
	FIntVector Cell = FIntVector::ZeroValue;
};

struct FMaterialCacheFieldLeafTreeNode
{
	/** Octants with a subdivided child */
	uint32 SplitMask = 0;

	/** Octants holding a leaf */
	uint32 LeafMask = 0;
};

struct FMaterialCacheFieldLeafTreeCellLeaf
{
	/** Flat cell index in the lattice */
	int32 Cell = 0;

	/** Source leaf index */
	int32 Leaf = 0;
};

struct FMaterialCacheFieldLeafTreeContext
{
	/** Leaves and corner values being baked */
	const FMaterialCacheFieldSource& Source;

	/** Slots and records under construction */
	FMaterialCacheFieldLeafTreeBake& Bake;

	/** Source leaf index by region key */
	TMap<uint64, int32> LeafByKey;

	/** Record index per source leaf */
	TArray<int32> RecordOfLeaf;
};

static uint64 MakeLeafTreeKey(int32 Depth, const FIntVector& Cell)
{
	return (static_cast<uint64>(Depth) << GMaterialCacheFieldLeafTreeKeyDepthShift)
		| (static_cast<uint64>(Cell.X) << (2 * GMaterialCacheFieldLeafTreeKeyAxisBits))
		| (static_cast<uint64>(Cell.Y) << GMaterialCacheFieldLeafTreeKeyAxisBits)
		| static_cast<uint64>(Cell.Z);
}

static uint64 MakeLeafTreeKey(const FMaterialCacheFieldLeafTreeRegion& Region)
{
	return MakeLeafTreeKey(Region.Depth, Region.Cell);
}

static FIntVector ShiftLeafTreeCell(const FIntVector& Cell, int32 Shift)
{
	return FIntVector(Cell.X >> Shift, Cell.Y >> Shift, Cell.Z >> Shift);
}

static int32 LeafTreeOctantOf(const FIntVector& Cell)
{
	return (Cell.X & 1) * 4 + (Cell.Y & 1) * 2 + (Cell.Z & 1);
}

static FMaterialCacheFieldLeafTreeRegion LeafTreeChildOf(const FMaterialCacheFieldLeafTreeRegion& Region, int32 Octant)
{
	FMaterialCacheFieldLeafTreeRegion Child;
	Child.Depth = Region.Depth + 1;
	Child.Cell  = Region.Cell * 2 + FIntVector(Octant >> 2, (Octant >> 1) & 1, Octant & 1);

	return Child;
}

static int32 AllocateLeafTreeRecord(FMaterialCacheFieldLeafTreeContext& Ctx, int32 LeafIndex)
{
	int32& Record = Ctx.RecordOfLeaf[LeafIndex];
	if (Record != INDEX_NONE)
	{
		return Record;
	}

	const FMaterialCacheFieldSource::FLeaf& Leaf = Ctx.Source.Leaves[LeafIndex];

	uint32 Words[MATERIAL_CACHE_FIELD_CELL_CORNERS];
	for (int32 Corner = 0; Corner < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Corner)
	{
		const FVector2f& Value = Ctx.Source.CornerValues[Leaf.Corners[Corner]];

		Words[Corner] = 
			static_cast<uint32>(QuantizeMaterialCacheFieldChannel(Value.X, Ctx.Bake.OutOfRangeCount))
			| (static_cast<uint32>(QuantizeMaterialCacheFieldChannel(Value.Y, Ctx.Bake.OutOfRangeCount)) << GMaterialCacheFieldLeafTreeCornerBits);
	}

	Record = Ctx.Bake.Records.Num() / MATERIAL_CACHE_FIELD_LEAF_UINT4S;
	
	Ctx.Bake.Records.Add(FUintVector4(Words[0], Words[1], Words[2], Words[3]));
	Ctx.Bake.Records.Add(FUintVector4(Words[4], Words[5], Words[6], Words[7]));

	return Record;
}

static void WriteLeafTreeNodes(FMaterialCacheFieldLeafTreeContext& Ctx, const FMaterialCacheFieldLeafTreeRegion& Region, const TMap<uint64, FMaterialCacheFieldLeafTreeNode>& Nodes, int32 SlotIndex)
{
	uint32 Words[MATERIAL_CACHE_FIELD_LEAF_NODE_WORDS] = {};
	int32  First = INDEX_NONE;

	// Breadth first, so children and leaves address by prefix counts
	TArray<FMaterialCacheFieldLeafTreeRegion, TInlineAllocator<MATERIAL_CACHE_FIELD_LEAF_SLOT_NODES>> Queue;
	Queue.Add(Region);

	for (int32 i = 0; i < Queue.Num(); ++i)
	{
		const FMaterialCacheFieldLeafTreeNode& Node = Nodes.FindChecked(MakeLeafTreeKey(Queue[i]));

		Words[i / MATERIAL_CACHE_FIELD_LEAF_NODES_PER_WORD] |= (Node.SplitMask | (Node.LeafMask << MATERIAL_CACHE_FIELD_LEAF_OCTANT_BITS)) << ((i % MATERIAL_CACHE_FIELD_LEAF_NODES_PER_WORD) * MATERIAL_CACHE_FIELD_LEAF_NODE_BITS);

		for (int32 Octant = 0; Octant < GMaterialCacheFieldLeafTreeOctants; ++Octant)
		{
			const FMaterialCacheFieldLeafTreeRegion Child = LeafTreeChildOf(Queue[i], Octant);

			if (Node.LeafMask & (1u << Octant))
			{
				const int32 Record = AllocateLeafTreeRecord(Ctx, Ctx.LeafByKey.FindChecked(MakeLeafTreeKey(Child)));
				First = First == INDEX_NONE ? Record : First;
			}
			else if (Node.SplitMask & (1u << Octant))
			{
				Queue.Add(Child);
			}
		}
	}

	Ctx.Bake.Slots[SlotIndex]     = FUintVector4(FMath::Max(First, 0) * MATERIAL_CACHE_FIELD_LEAF_UINT4S, MATERIAL_CACHE_FIELD_LEAF_KIND_TREE, Words[0], Words[1]);
	Ctx.Bake.Slots[SlotIndex + 1] = FUintVector4(Words[2], Words[3], Words[4], Words[5]);
}

static bool BuildLeafTreeSlot(FMaterialCacheFieldLeafTreeContext& Ctx, const FMaterialCacheFieldLeafTreeRegion& Region, TConstArrayView<int32> LeafIndices, int32 Level, int32 SlotIndex)
{
	// One leaf the size of the region?
	for (int32 LeafIndex : LeafIndices)
	{
		if (Ctx.Source.Leaves[LeafIndex].Depth == Region.Depth)
		{
			Ctx.Bake.Slots[SlotIndex] = FUintVector4(AllocateLeafTreeRecord(Ctx, LeafIndex) * MATERIAL_CACHE_FIELD_LEAF_UINT4S, MATERIAL_CACHE_FIELD_LEAF_KIND_COARSE, 0u, 0u);
			return true;
		}
	}

	// Internal nodes of the leaves below the region
	TMap<uint64, FMaterialCacheFieldLeafTreeNode> Nodes;
	for (int32 LeafIndex : LeafIndices)
	{
		const FMaterialCacheFieldSource::FLeaf& Leaf = Ctx.Source.Leaves[LeafIndex];
		const FIntVector LeafCell(Leaf.Cell[0], Leaf.Cell[1], Leaf.Cell[2]);

		for (int32 Depth = Region.Depth; Depth < Leaf.Depth; ++Depth)
		{
			FMaterialCacheFieldLeafTreeNode& Node = Nodes.FindOrAdd(MakeLeafTreeKey(Depth, ShiftLeafTreeCell(LeafCell, Leaf.Depth - Depth)));

			const uint32 Bit = 1u << LeafTreeOctantOf(ShiftLeafTreeCell(LeafCell, Leaf.Depth - Depth - 1));
			if (Depth + 1 < Leaf.Depth)
			{
				Node.SplitMask |= Bit;
			}
			else
			{
				Node.LeafMask |= Bit;
			}
		}
	}

	if (Nodes.Num() <= static_cast<int32>(MATERIAL_CACHE_FIELD_LEAF_SLOT_NODES))
	{
		WriteLeafTreeNodes(Ctx, Region, Nodes, SlotIndex);
		return true;
	}

	// Too deep for one slot, and the chain is what bounds the sample latency
	if (Level + 1 > GMaterialCacheFieldLeafTreeMaxExtensionLevels)
	{
		return false;
	}

	// Eight child slots one level down, empty where nothing reaches
	const int32 ChildBase = Ctx.Bake.Slots.Num();
	Ctx.Bake.Slots.AddZeroed(GMaterialCacheFieldLeafTreeOctants * MATERIAL_CACHE_FIELD_LEAF_UINT4S);
	Ctx.Bake.Slots[SlotIndex] = FUintVector4(static_cast<uint32>(ChildBase), MATERIAL_CACHE_FIELD_LEAF_KIND_EXTENSION, 0u, 0u);

	TArray<int32> Under;
	for (int32 Octant = 0; Octant < GMaterialCacheFieldLeafTreeOctants; ++Octant)
	{
		const FMaterialCacheFieldLeafTreeRegion Child = LeafTreeChildOf(Region, Octant);

		Under.Reset();
		for (int32 LeafIndex : LeafIndices)
		{
			const FMaterialCacheFieldSource::FLeaf& Leaf = Ctx.Source.Leaves[LeafIndex];
			if (ShiftLeafTreeCell(FIntVector(Leaf.Cell[0], Leaf.Cell[1], Leaf.Cell[2]), Leaf.Depth - Child.Depth) == Child.Cell)
			{
				Under.Add(LeafIndex);
			}
		}

		if (!Under.IsEmpty() && !BuildLeafTreeSlot(Ctx, Child, Under, Level + 1, ChildBase + Octant * MATERIAL_CACHE_FIELD_LEAF_UINT4S))
		{
			return false;
		}
	}

	return true;
}

static bool WriteLeafTreeCoarse(FMaterialCacheFieldLeafTreeContext& Ctx, const FMaterialCacheFieldLeafTreeLattice& Lattice, int32 LeafIndex)
{
	const FMaterialCacheFieldSource::FLeaf& Leaf = Ctx.Source.Leaves[LeafIndex];

	const int32 Shift = Lattice.Depth - Leaf.Depth;
	if (Shift > static_cast<int32>(MATERIAL_CACHE_FIELD_LEAF_COARSE_OFFSET_BITS))
	{
		return false;
	}

	const uint32     Record = AllocateLeafTreeRecord(Ctx, LeafIndex) * MATERIAL_CACHE_FIELD_LEAF_UINT4S;
	const FIntVector Min    = FIntVector(Leaf.Cell[0], Leaf.Cell[1], Leaf.Cell[2]) * (1 << Shift) - Lattice.Origin;
	const FIntVector Max    = Min + FIntVector(1 << Shift);

	// Every cell inside the leaf shares its record
	for (int32 z = FMath::Max(Min.Z, 0); z < FMath::Min(Max.Z, Lattice.CellGrid.Z); ++z)
	{
		for (int32 y = FMath::Max(Min.Y, 0); y < FMath::Min(Max.Y, Lattice.CellGrid.Y); ++y)
		{
			for (int32 x = FMath::Max(Min.X, 0); x < FMath::Min(Max.X, Lattice.CellGrid.X); ++x)
			{
				const FIntVector Offset = FIntVector(x, y, z) - Min;
				const uint32 Meta = static_cast<uint32>(Shift)
					| (static_cast<uint32>(Offset.X) << MATERIAL_CACHE_FIELD_LEAF_COARSE_SHIFT_BITS)
					| (static_cast<uint32>(Offset.Y) << (MATERIAL_CACHE_FIELD_LEAF_COARSE_SHIFT_BITS + MATERIAL_CACHE_FIELD_LEAF_COARSE_OFFSET_BITS))
					| (static_cast<uint32>(Offset.Z) << (MATERIAL_CACHE_FIELD_LEAF_COARSE_SHIFT_BITS + 2u * MATERIAL_CACHE_FIELD_LEAF_COARSE_OFFSET_BITS));

				const int32 Flat = (z * Lattice.CellGrid.Y + y) * Lattice.CellGrid.X + x;
				Ctx.Bake.Slots[Flat * MATERIAL_CACHE_FIELD_LEAF_UINT4S] = FUintVector4(Record, MATERIAL_CACHE_FIELD_LEAF_KIND_COARSE | (Meta << MATERIAL_CACHE_FIELD_LEAF_META_SHIFT), 0u, 0u);
			}
		}
	}

	return true;
}

bool BuildMaterialCacheFieldLeafTree(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldLeafTreeLattice& Lattice, FMaterialCacheFieldLeafTreeBake& OutBake)
{
	OutBake = FMaterialCacheFieldLeafTreeBake();

	const int32 CellCount = Lattice.CellGrid.X * Lattice.CellGrid.Y * Lattice.CellGrid.Z;
	if (CellCount <= 0)
	{
		return false;
	}

	OutBake.Slots.SetNumZeroed(CellCount * MATERIAL_CACHE_FIELD_LEAF_UINT4S);
	OutBake.Records.Reserve(Source.Leaves.Num() * MATERIAL_CACHE_FIELD_LEAF_UINT4S);

	FMaterialCacheFieldLeafTreeContext Ctx { Source, OutBake };
	Ctx.RecordOfLeaf.Init(INDEX_NONE, Source.Leaves.Num());
	Ctx.LeafByKey.Reserve(Source.Leaves.Num());

	TArray<FMaterialCacheFieldLeafTreeCellLeaf> CellLeaves;

	// Leaves above the lattice cover cells, leaves below sort into them
	for (int32 LeafIndex = 0; LeafIndex < Source.Leaves.Num(); ++LeafIndex)
	{
		const FMaterialCacheFieldSource::FLeaf& Leaf = Source.Leaves[LeafIndex];
		const FIntVector LeafCell(Leaf.Cell[0], Leaf.Cell[1], Leaf.Cell[2]);

		Ctx.LeafByKey.Add(MakeLeafTreeKey(Leaf.Depth, LeafCell), LeafIndex);

		if (Leaf.Depth <= Lattice.Depth)
		{
			if (!WriteLeafTreeCoarse(Ctx, Lattice, LeafIndex))
			{
				return false;
			}

			continue;
		}

		const FIntVector Cell = ShiftLeafTreeCell(LeafCell, Leaf.Depth - Lattice.Depth) - Lattice.Origin;

		FMaterialCacheFieldLeafTreeCellLeaf& Entry = CellLeaves.AddDefaulted_GetRef();
		Entry.Cell = (Cell.Z * Lattice.CellGrid.Y + Cell.Y) * Lattice.CellGrid.X + Cell.X;
		Entry.Leaf = LeafIndex;
	}

	CellLeaves.Sort([](const FMaterialCacheFieldLeafTreeCellLeaf& A, const FMaterialCacheFieldLeafTreeCellLeaf& B)
	{
		return A.Cell != B.Cell ? A.Cell < B.Cell : A.Leaf < B.Leaf;
	});

	TArray<int32> LeafIndices;

	// One tree per reached cell
	for (int32 Begin = 0; Begin < CellLeaves.Num();)
	{
		const int32 Cell = CellLeaves[Begin].Cell;

		LeafIndices.Reset();
		for (; Begin < CellLeaves.Num() && CellLeaves[Begin].Cell == Cell; ++Begin)
		{
			LeafIndices.Add(CellLeaves[Begin].Leaf);
		}

		FMaterialCacheFieldLeafTreeRegion Region;
		Region.Depth = Lattice.Depth;
		Region.Cell  = Lattice.Origin + FIntVector(Cell % Lattice.CellGrid.X, (Cell / Lattice.CellGrid.X) % Lattice.CellGrid.Y, Cell / (Lattice.CellGrid.X * Lattice.CellGrid.Y));

		if (!BuildLeafTreeSlot(Ctx, Region, LeafIndices, 0, Cell * MATERIAL_CACHE_FIELD_LEAF_UINT4S))
		{
			return false;
		}
	}

	return true;
}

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
				DecodeLeafTreeSlot(Slots, static_cast<int32>(Lo.X) + Octant * MATERIAL_CACHE_FIELD_LEAF_UINT4S, LeafTreeChildOf(Region, Octant), OutLeaves);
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
			const FMaterialCacheFieldLeafTreeRegion Child = LeafTreeChildOf(Queue[i], Octant);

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
