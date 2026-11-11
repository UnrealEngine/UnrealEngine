// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialCache/MaterialCacheFieldFootprint.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldBulk.h"
#include "MaterialCache/MaterialCacheFieldLeafTree.h"
#include "Serialization/Archive.h"

static constexpr float GMaterialCacheFieldFootprintLeafSize = 400.0f;
static constexpr float GMaterialCacheFieldFootprintUVTolerance = 1.0f / 16.0f;
static constexpr float GMaterialCacheFieldFootprintRegionMergeGap = 1.0f / 256.0f;
static constexpr float GMaterialCacheFieldFootprintSeedUVSlack = 1.0f / 4096.0f;
static constexpr int32 GMaterialCacheFieldFootprintMaxLeavesLog2 = 18;
static constexpr uint32 GMaterialCacheFieldFootprintUVBits = 16u;
static constexpr uint32 GMaterialCacheFieldFootprintUVMask = (1u << GMaterialCacheFieldFootprintUVBits) - 1u;
static constexpr uint32 GMaterialCacheFieldFootprintMaskShift = 23u;
static constexpr uint32 GMaterialCacheFieldFootprintMaskBits = 0xFFu;
static constexpr uint32 GMaterialCacheFieldFootprintChildMask = (1u << GMaterialCacheFieldFootprintMaskShift) - 1u;
static constexpr uint32 GMaterialCacheFieldFootprintMaxNodes = 1u << GMaterialCacheFieldFootprintMaskShift;
static constexpr uint32 GMaterialCacheFieldFootprintCutBit = 1u << 31u;
static constexpr uint8 GMaterialCacheFieldFootprintDefined = 1u;
static constexpr uint8 GMaterialCacheFieldFootprintCut = 2u;
static constexpr uint8 GMaterialCacheFieldFootprintMixedCut = 4u;
static constexpr int32 GMaterialCacheFieldFootprintCornersPerUint4 = 4;

struct FMaterialCacheFieldFootprintCell
{
	/** Smallest quantized u of the defined cells inside */
	uint16 MinU = MAX_uint16;

	/** Smallest quantized v of the defined cells inside */
	uint16 MinV = MAX_uint16;

	/** Largest quantized u of the defined cells inside */
	uint16 MaxU = 0;

	/** Largest quantized v of the defined cells inside */
	uint16 MaxV = 0;

	/** Defined, cut and mixed cut bits */
	uint8 Flags = 0;
};

struct FMaterialCacheFieldFootprintPiece
{
	/** Lattice cells per axis of the field */
	FIntVector Grid = FIntVector::ZeroValue;

	/** Lattice cell coordinate */
	FIntVector Coord = FIntVector::ZeroValue;

	/** Subdivisions of the lattice cell per axis */
	FIntVector Splits = FIntVector(1);
};

struct FMaterialCacheFieldFootprintLevels
{
	/** Leaf grid splits per axis */
	FIntVector Splits = FIntVector::ZeroValue;

	/** Cells per depth, root first, leaves last */
	TArray<TArray<FMaterialCacheFieldFootprintCell>> Cells;
};

static FIntVector GetFootprintLevelDims(const FIntVector& Splits, int32 Depth)
{
	return FIntVector(
		1 << FMath::Min(Depth, Splits.X),
		1 << FMath::Min(Depth, Splits.Y),
		1 << FMath::Min(Depth, Splits.Z)
	);
}

static int32 GetFootprintCellIndex(const FIntVector& Dims, const FIntVector& Coord)
{
	return (Coord.Z * Dims.Y + Coord.Y) * Dims.X + Coord.X;
}

static bool HasFootprintChild(const FIntVector& Splits, int32 Depth, int32 Child)
{
	const FIntVector Bit(Child & 1, (Child >> 1) & 1, Child >> 2);

	return (Bit.X == 0 || Depth < Splits.X) && (Bit.Y == 0 || Depth < Splits.Y) && (Bit.Z == 0 || Depth < Splits.Z);
}

static FIntVector GetFootprintChildCoord(const FIntVector& Splits, int32 Depth, const FIntVector& Coord, int32 Child)
{
	const FIntVector Bit(Child & 1, (Child >> 1) & 1, Child >> 2);

	return FIntVector(
		Depth < Splits.X ? 2 * Coord.X + Bit.X : Coord.X,
		Depth < Splits.Y ? 2 * Coord.Y + Bit.Y : Coord.Y,
		Depth < Splits.Z ? 2 * Coord.Z + Bit.Z : Coord.Z
	);
}

static uint32 PackFootprintUV(uint16 U, uint16 V)
{
	return static_cast<uint32>(U) | (static_cast<uint32>(V) << GMaterialCacheFieldFootprintUVBits);
}

static FVector2f UnpackFootprintUV(uint32 Packed)
{
	return FVector2f(static_cast<float>(Packed & GMaterialCacheFieldFootprintUVMask), static_cast<float>(Packed >> GMaterialCacheFieldFootprintUVBits));
}

static void AccumulateFootprintCell(FMaterialCacheFieldFootprintCell& InOut, const FMaterialCacheFieldFootprintCell& Cell)
{
	if ((Cell.Flags & GMaterialCacheFieldFootprintDefined) == 0)
	{
		return;
	}

	InOut.MinU   = FMath::Min(InOut.MinU, Cell.MinU);
	InOut.MinV   = FMath::Min(InOut.MinV, Cell.MinV);
	InOut.MaxU   = FMath::Max(InOut.MaxU, Cell.MaxU);
	InOut.MaxV   = FMath::Max(InOut.MaxV, Cell.MaxV);
	InOut.Flags |= Cell.Flags;
}

static FIntVector ChooseFootprintSplits(const FMaterialCacheFieldDesc& Desc, int32 MaxLog2N)
{
	FIntVector Splits = FIntVector::ZeroValue;

	for (int32 i = 0; i < 3; ++i)
	{
		if (Desc.InvExtent[i] <= 0.0f)
		{
			continue;
		}

		const double Extent = 1.0 / Desc.InvExtent[i];
		const int32  Finest = static_cast<int32>(FMath::CeilLogTwo(static_cast<uint32>(Desc.CellGrid[i]))) + MaxLog2N;

		while (Splits[i] < Finest && Extent / static_cast<double>(1ll << Splits[i]) > GMaterialCacheFieldFootprintLeafSize)
		{
			Splits[i]++;
		}
	}

	// Trim the widest axis until the leaf grid fits the cap
	while (Splits.X + Splits.Y + Splits.Z > GMaterialCacheFieldFootprintMaxLeavesLog2)
	{
		int32 Widest = 0;
		for (int32 i = 1; i < 3; ++i)
		{
			Widest = Splits[i] > Splits[Widest] ? i : Widest;
		}

		Splits[Widest]--;
	}

	return Splits;
}

static void AccumulateFootprintCorner(FMaterialCacheFieldFootprintCell& InOut, uint16 U, uint16 V)
{
	InOut.MinU = FMath::Min(InOut.MinU, U);
	InOut.MinV = FMath::Min(InOut.MinV, V);
	InOut.MaxU = FMath::Max(InOut.MaxU, U);
	InOut.MaxV = FMath::Max(InOut.MaxV, V);
}

static bool ReadDenseFootprintCell(const FMaterialCacheFieldDesc& Desc, const FMaterialCacheFieldBlobView& Blob, const FIntVector& Cell, FMaterialCacheFieldFootprintCell& OutCell)
{
	const FIntVector Size   = GetMaterialCacheFieldDenseSize(Desc);
	const uint16*    Texels = reinterpret_cast<const uint16*>(Blob.Payload.GetData());

	OutCell = FMaterialCacheFieldFootprintCell();

	for (int32 Corner = 0; Corner < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Corner)
	{
		const FIntVector CornerOffset(Corner & 1, (Corner >> 1) & 1, Corner >> 2);
		const FIntVector Texel = Desc.bDensePadded ? Cell * 2 + CornerOffset : Cell + CornerOffset;
		const int32      Index = ((Texel.Z * Size.Y + Texel.Y) * Size.X + Texel.X) * MATERIAL_CACHE_FIELD_CHANNELS;

		// Any sentinel corner leaves the cell undefined
		const uint16 U = Texels[Index];
		const uint16 V = Texels[Index + 1];
		if (U == MATERIAL_CACHE_FIELD_SENTINEL && V == MATERIAL_CACHE_FIELD_SENTINEL)
		{
			return false;
		}

		AccumulateFootprintCorner(OutCell, U, V);
	}

	OutCell.Flags = GMaterialCacheFieldFootprintDefined | (Desc.bDensePadded ? GMaterialCacheFieldFootprintCut : 0);

	return true;
}

static FMaterialCacheFieldFootprintCell ReadLeafRecordCell(const FMaterialCacheFieldBlobView& Blob, int32 Record)
{
	FMaterialCacheFieldFootprintCell Out;

	for (int32 Corner = 0; Corner < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Corner)
	{
		const uint32 Packed = Blob.LeafRecords[Record * MATERIAL_CACHE_FIELD_LEAF_UINT4S + Corner / GMaterialCacheFieldFootprintCornersPerUint4][Corner % GMaterialCacheFieldFootprintCornersPerUint4];

		AccumulateFootprintCorner(
			Out,
			static_cast<uint16>(Packed & GMaterialCacheFieldFootprintUVMask),
			static_cast<uint16>(Packed >> GMaterialCacheFieldFootprintUVBits)
		);
	}

	Out.Flags = GMaterialCacheFieldFootprintDefined;

	return Out;
}

static void SpreadFootprintCell(const FMaterialCacheFieldFootprintCell& Value, const FMaterialCacheFieldFootprintPiece& Piece, const FIntVector& Cell, const FIntVector& LeafDims, TArray<FMaterialCacheFieldFootprintCell>& InOutLeaves)
{
	const FVector LeavesPerPiece = FVector(LeafDims) / FVector(Piece.Grid);

	// Leaves the cell box touches
	FIntVector Lo;
	FIntVector Hi;
	for (int32 i = 0; i < 3; ++i)
	{
		const double CellMin = (Piece.Coord[i] + Cell[i] / static_cast<double>(Piece.Splits[i])) * LeavesPerPiece[i];
		const double CellMax = (Piece.Coord[i] + (Cell[i] + 1) / static_cast<double>(Piece.Splits[i])) * LeavesPerPiece[i];

		Lo[i] = FMath::Clamp(FMath::FloorToInt32(CellMin), 0, LeafDims[i] - 1);
		Hi[i] = FMath::Clamp(FMath::CeilToInt32(CellMax) - 1, Lo[i], LeafDims[i] - 1);
	}

	for (int32 z = Lo.Z; z <= Hi.Z; ++z)
	{
		for (int32 y = Lo.Y; y <= Hi.Y; ++y)
		{
			for (int32 x = Lo.X; x <= Hi.X; ++x)
			{
				AccumulateFootprintCell(InOutLeaves[GetFootprintCellIndex(LeafDims, FIntVector(x, y, z))], Value);
			}
		}
	}
}

static void GatherDenseLeaves(const FMaterialCacheFieldDesc& Desc, const FMaterialCacheFieldBlobView& Blob, const FIntVector& LeafDims, TArray<FMaterialCacheFieldFootprintCell>& OutLeaves)
{
	OutLeaves.SetNum(LeafDims.X * LeafDims.Y * LeafDims.Z);

	FMaterialCacheFieldFootprintPiece Piece;
	Piece.Grid   = FIntVector(1);
	Piece.Splits = Desc.DenseResolution;

	for (int32 z = 0; z < Desc.DenseResolution.Z; ++z)
	{
		for (int32 y = 0; y < Desc.DenseResolution.Y; ++y)
		{
			for (int32 x = 0; x < Desc.DenseResolution.X; ++x)
			{
				const FIntVector Cell(x, y, z);

				FMaterialCacheFieldFootprintCell Value;
				if (ReadDenseFootprintCell(Desc, Blob, Cell, Value))
				{
					SpreadFootprintCell(Value, Piece, Cell, LeafDims, OutLeaves);
				}
			}
		}
	}
}

static void GatherLeafTreeLeaves(const FMaterialCacheFieldDesc& Desc, const FMaterialCacheFieldBlobView& Blob, const FIntVector& LeafDims, TArray<FMaterialCacheFieldFootprintCell>& OutLeaves)
{
	const FIntVector& CellGrid = Desc.CellGrid;

	OutLeaves.SetNum(LeafDims.X * LeafDims.Y * LeafDims.Z);

	TArray<FMaterialCacheFieldLeafTreeLeaf> Leaves;

	for (int32 Flat = 0; Flat < CellGrid.X * CellGrid.Y * CellGrid.Z; ++Flat)
	{
		DecodeMaterialCacheFieldLeafTreeCell(Blob.LeafSlots, Flat, Leaves);

		for (const FMaterialCacheFieldLeafTreeLeaf& Leaf : Leaves)
		{
			if (!Blob.LeafRecords.IsValidIndex(Leaf.Record * MATERIAL_CACHE_FIELD_LEAF_UINT4S + 1))
			{
				continue;
			}

			FMaterialCacheFieldFootprintPiece Piece;
			Piece.Grid   = CellGrid;
			Piece.Coord  = FIntVector(Flat % CellGrid.X, (Flat / CellGrid.X) % CellGrid.Y, Flat / (CellGrid.X * CellGrid.Y));
			Piece.Splits = FIntVector(1 << Leaf.Depth);

			SpreadFootprintCell(ReadLeafRecordCell(Blob, Leaf.Record), Piece, Leaf.Cell, LeafDims, OutLeaves);
		}
	}
}

static int32 GetLeafTreeMaxDepth(const FMaterialCacheFieldDesc& Desc, const FMaterialCacheFieldBlobView& Blob)
{
	TArray<FMaterialCacheFieldLeafTreeLeaf> Leaves;

	int32 MaxDepth = 0;
	for (int32 Flat = 0; Flat < Desc.CellGrid.X * Desc.CellGrid.Y * Desc.CellGrid.Z; ++Flat)
	{
		DecodeMaterialCacheFieldLeafTreeCell(Blob.LeafSlots, Flat, Leaves);

		for (const FMaterialCacheFieldLeafTreeLeaf& Leaf : Leaves)
		{
			MaxDepth = FMath::Max(MaxDepth, Leaf.Depth);
		}
	}

	return MaxDepth;
}

static FMaterialCacheFieldFootprintCell ReduceFootprintCell(const FIntVector& Splits, int32 Depth, const FIntVector& Coord, const TArray<FMaterialCacheFieldFootprintCell>& Below)
{
	const FIntVector BelowDims = GetFootprintLevelDims(Splits, Depth + 1);

	FMaterialCacheFieldFootprintCell Cell;
	bool bAnyCut   = false;
	bool bAnyUncut = false;

	for (int32 Child = 0; Child < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Child)
	{
		if (!HasFootprintChild(Splits, Depth, Child))
		{
			continue;
		}

		const FMaterialCacheFieldFootprintCell& ChildCell = Below[GetFootprintCellIndex(BelowDims, GetFootprintChildCoord(Splits, Depth, Coord, Child))];
		if (ChildCell.Flags & GMaterialCacheFieldFootprintDefined)
		{
			bAnyCut   |= (ChildCell.Flags & GMaterialCacheFieldFootprintCut) != 0;
			bAnyUncut |= (ChildCell.Flags & GMaterialCacheFieldFootprintCut) == 0;
		}

		AccumulateFootprintCell(Cell, ChildCell);
	}

	// A coarse node may only stand in for children that agree on the cut
	if (bAnyCut && bAnyUncut)
	{
		Cell.Flags |= GMaterialCacheFieldFootprintMixedCut;
	}

	return Cell;
}

static void ReduceFootprintLevel(const FIntVector& Splits, int32 Depth, const TArray<FMaterialCacheFieldFootprintCell>& Below, TArray<FMaterialCacheFieldFootprintCell>& OutLevel)
{
	const FIntVector Dims = GetFootprintLevelDims(Splits, Depth);

	OutLevel.SetNum(Dims.X * Dims.Y * Dims.Z);

	for (int32 z = 0; z < Dims.Z; ++z)
	{
		for (int32 y = 0; y < Dims.Y; ++y)
		{
			for (int32 x = 0; x < Dims.X; ++x)
			{
				const FIntVector Coord(x, y, z);
				OutLevel[GetFootprintCellIndex(Dims, Coord)] = ReduceFootprintCell(Splits, Depth, Coord, Below);
			}
		}
	}
}

static void AppendFootprintNode(const FMaterialCacheFieldFootprintCell& Cell, FMaterialCacheFieldFootprint& InOutFootprint)
{
	FMaterialCacheFieldFootprintNode& Node = InOutFootprint.Nodes.AddDefaulted_GetRef();
	Node.PackedMin = PackFootprintUV(Cell.MinU, Cell.MinV);
	Node.PackedMax = PackFootprintUV(Cell.MaxU, Cell.MaxV);
}

static bool EmitFootprintNodes(const FMaterialCacheFieldFootprintLevels& Levels, uint32 ToleranceQ, FMaterialCacheFieldFootprint& OutFootprint)
{
	const FIntVector& Splits   = Levels.Splits;
	const int32       MaxDepth = Levels.Cells.Num() - 1;

	OutFootprint.LeafSplits = Splits;

	// Breadth first, children of a node are contiguous
	TArray<FIntVector4> Pending;
	Pending.Add(FIntVector4(0, 0, 0, 0));
	AppendFootprintNode(Levels.Cells[0][0], OutFootprint);

	for (int32 Index = 0; Index < Pending.Num(); ++Index)
	{
		const FIntVector Coord(Pending[Index].X, Pending[Index].Y, Pending[Index].Z);
		const int32      Depth = Pending[Index].W;
		const FMaterialCacheFieldFootprintCell& Cell = Levels.Cells[Depth][GetFootprintCellIndex(GetFootprintLevelDims(Splits, Depth), Coord)];

		// Tight enough in UV, and one answer on the cut? Then the node stands for everything below
		const bool bWithinTolerance = static_cast<uint32>(Cell.MaxU - Cell.MinU) <= ToleranceQ
			&& static_cast<uint32>(Cell.MaxV - Cell.MinV) <= ToleranceQ
			&& (Cell.Flags & GMaterialCacheFieldFootprintMixedCut) == 0;

		const uint32 FirstChild = static_cast<uint32>(OutFootprint.Nodes.Num());
		const int32  ChildCount = Depth < MaxDepth && !bWithinTolerance ? MATERIAL_CACHE_FIELD_CELL_CORNERS : 0;
		uint32 Mask = 0;

		for (int32 Child = 0; Child < ChildCount; ++Child)
		{
			if (!HasFootprintChild(Splits, Depth, Child))
			{
				continue;
			}

			const FIntVector ChildCoord = GetFootprintChildCoord(Splits, Depth, Coord, Child);
			const FMaterialCacheFieldFootprintCell& ChildCell = Levels.Cells[Depth + 1][GetFootprintCellIndex(GetFootprintLevelDims(Splits, Depth + 1), ChildCoord)];
			if ((ChildCell.Flags & GMaterialCacheFieldFootprintDefined) == 0)
			{
				continue;
			}

			Mask |= 1u << Child;
			Pending.Add(FIntVector4(ChildCoord.X, ChildCoord.Y, ChildCoord.Z, Depth + 1));
			AppendFootprintNode(ChildCell, OutFootprint);
		}

		if (static_cast<uint32>(OutFootprint.Nodes.Num()) > GMaterialCacheFieldFootprintMaxNodes)
		{
			OutFootprint = FMaterialCacheFieldFootprint();
			return false;
		}

		OutFootprint.Nodes[Index].PackedChildren = FirstChild
			| (Mask << GMaterialCacheFieldFootprintMaskShift)
			| ((Cell.Flags & GMaterialCacheFieldFootprintCut) ? GMaterialCacheFieldFootprintCutBit : 0u);
	}

	return true;
}

bool BuildMaterialCacheFieldFootprint(const FMaterialCacheFieldDesc& Desc, const FMaterialCacheFieldBlobView& Blob, FMaterialCacheFieldFootprint& OutFootprint)
{
	OutFootprint = FMaterialCacheFieldFootprint();

	const bool       bSparse    = Desc.Storage == EMaterialCacheFieldStorage::Sparse;
	const FIntVector DenseSize  = GetMaterialCacheFieldDenseSize(Desc);
	const bool       bHasVolume = bSparse || (Desc.DenseResolution.GetMin() > 0 && Blob.Payload.Num() == DenseSize.X * DenseSize.Y * DenseSize.Z * MATERIAL_CACHE_FIELD_TEXEL_BYTES);
	if (Desc.CellGrid.GetMin() <= 0 || !bHasVolume)
	{
		return false;
	}

	const int32 MaxLog2N = bSparse ? GetLeafTreeMaxDepth(Desc, Blob) : static_cast<int32>(FMath::CeilLogTwo(static_cast<uint32>(Desc.DenseResolution.GetMax())));

	FMaterialCacheFieldFootprintLevels Levels;
	Levels.Splits = ChooseFootprintSplits(Desc, MaxLog2N);

	const int32 MaxDepth = Levels.Splits.GetMax();
	Levels.Cells.SetNum(MaxDepth + 1);

	// Leaves first, then each coarser level from the one below
	switch (Desc.Storage)
	{
	case EMaterialCacheFieldStorage::Sparse:
		GatherLeafTreeLeaves(Desc, Blob, GetFootprintLevelDims(Levels.Splits, MaxDepth), Levels.Cells[MaxDepth]);
		break;
	default:
		GatherDenseLeaves(Desc, Blob, GetFootprintLevelDims(Levels.Splits, MaxDepth), Levels.Cells[MaxDepth]);
		break;
	}

	for (int32 Depth = MaxDepth - 1; Depth >= 0; --Depth)
	{
		ReduceFootprintLevel(Levels.Splits, Depth, Levels.Cells[Depth + 1], Levels.Cells[Depth]);
	}

	// Nothing defined anywhere?
	if ((Levels.Cells[0][0].Flags & GMaterialCacheFieldFootprintDefined) == 0)
	{
		return true;
	}

	const uint32 ToleranceQ = static_cast<uint32>(FMath::Clamp(FMath::RoundToInt32(GMaterialCacheFieldFootprintUVTolerance * MATERIAL_CACHE_FIELD_MAX_VALUE), 0, MATERIAL_CACHE_FIELD_MAX_VALUE));

	return EmitFootprintNodes(Levels, ToleranceQ, OutFootprint);
}

static FBox2f DequantizeFootprintBox(const FMaterialCacheFieldFootprintNode& Node)
{
	const float Scale = 1.0f / static_cast<float>(MATERIAL_CACHE_FIELD_SENTINEL);

	return FBox2f(UnpackFootprintUV(Node.PackedMin) * Scale, UnpackFootprintUV(Node.PackedMax) * Scale);
}

static bool CollectFootprintRegions(const FMaterialCacheFieldData& Field, const FBox& WorldBounds, bool bSplitRegions, TArray<FMaterialCacheFieldFootprintRegion>& OutRegions)
{
	if (!Field.Footprint.IsValid() || Field.Footprint->Nodes.IsEmpty() || !WorldBounds.IsValid)
	{
		return false;
	}

	const FMaterialCacheFieldFootprint& Footprint = *Field.Footprint;
	const FIntVector& Splits   = Footprint.LeafSplits;
	const FIntVector  LeafDims = GetFootprintLevelDims(Splits, Splits.GetMax());

	// Local box of the world box
	FBox Local(ForceInit);
	for (int32 Corner = 0; Corner < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Corner)
	{
		const FVector World(
			(Corner & 1) ? WorldBounds.Max.X : WorldBounds.Min.X,
			(Corner & 2) ? WorldBounds.Max.Y : WorldBounds.Min.Y,
			(Corner & 4) ? WorldBounds.Max.Z : WorldBounds.Min.Z
		);

		Local += Field.LocalToWorld.InverseTransformPosition(World);
	}

	// Leaf range, max exclusive
	FIntVector QueryLo;
	FIntVector QueryHi;
	for (int32 i = 0; i < 3; ++i)
	{
		const double Min = (Local.Min[i] - Field.Desc.Offset[i]) * Field.Desc.InvExtent[i] * LeafDims[i];
		const double Max = (Local.Max[i] - Field.Desc.Offset[i]) * Field.Desc.InvExtent[i] * LeafDims[i];

		QueryLo[i] = FMath::Clamp(FMath::FloorToInt32(Min), 0, LeafDims[i]);
		QueryHi[i] = FMath::Clamp(FMath::CeilToInt32(Max), 0, LeafDims[i]);

		if (QueryLo[i] >= QueryHi[i])
		{
			return false;
		}
	}

	TArray<FIntVector4, TInlineAllocator<64>> Stack;
	TArray<int32, TInlineAllocator<64>> StackNodes;
	Stack.Add(FIntVector4(0, 0, 0, 0));
	StackNodes.Add(0);

	while (!Stack.IsEmpty())
	{
		const FIntVector4 Entry     = Stack.Pop(EAllowShrinking::No);
		const int32       NodeIndex = StackNodes.Pop(EAllowShrinking::No);
		const FIntVector  Coord(Entry.X, Entry.Y, Entry.Z);
		const int32       Depth = Entry.W;
		const FMaterialCacheFieldFootprintNode& Node = Footprint.Nodes[NodeIndex];

		// Leaf range of the node
		bool bOverlaps = true;
		bool bInside   = true;
		for (int32 i = 0; i < 3; ++i)
		{
			const int32 Shift = FMath::Max(Splits[i] - Depth, 0);
			const int32 Lo    = Coord[i] << Shift;
			const int32 Hi    = (Coord[i] + 1) << Shift;

			bOverlaps = bOverlaps && Lo < QueryHi[i] && Hi > QueryLo[i];
			bInside   = bInside && Lo >= QueryLo[i] && Hi <= QueryHi[i];
		}

		if (!bOverlaps)
		{
			continue;
		}

		const uint32 Mask = (Node.PackedChildren >> GMaterialCacheFieldFootprintMaskShift) & GMaterialCacheFieldFootprintMaskBits;

		// Inside, or nothing finer? Splitting descends so separate islands stay apart
		if ((bInside && !bSplitRegions) || Mask == 0)
		{
			FMaterialCacheFieldFootprintRegion& Region = OutRegions.AddDefaulted_GetRef();
			Region.UVRect = DequantizeFootprintBox(Node);
			Region.bCut   = (Node.PackedChildren & GMaterialCacheFieldFootprintCutBit) != 0;
			continue;
		}

		const uint32 FirstChild = Node.PackedChildren & GMaterialCacheFieldFootprintChildMask;

		for (int32 Child = 0; Child < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Child)
		{
			if ((Mask & (1u << Child)) == 0)
			{
				continue;
			}

			const FIntVector ChildCoord = GetFootprintChildCoord(Splits, Depth, Coord, Child);
			Stack.Add(FIntVector4(ChildCoord.X, ChildCoord.Y, ChildCoord.Z, Depth + 1));
			StackNodes.Add(static_cast<int32>(FirstChild + FMath::CountBits(Mask & ((1u << Child) - 1u))));
		}
	}

	return !OutRegions.IsEmpty();
}

static void MergeFootprintRegions(TArray<FMaterialCacheFieldFootprintRegion>& InOutRegions)
{
	TArray<FMaterialCacheFieldFootprintRegion> Merged;
	TArray<int32>                              Active;

	// Sweep along U, a grown rect can reach new neighbours so repeat until stable
	for (bool bMerged = true; bMerged;)
	{
		bMerged = false;

		InOutRegions.Sort([](const FMaterialCacheFieldFootprintRegion& A, const FMaterialCacheFieldFootprintRegion& B) { return A.UVRect.Min.X < B.UVRect.Min.X; });

		Merged.Reset();
		Active.Reset();

		for (const FMaterialCacheFieldFootprintRegion& Region : InOutRegions)
		{
			int32 Target = INDEX_NONE;

			for (int32 i = Active.Num() - 1; i >= 0; --i)
			{
				const FBox2f& Candidate = Merged[Active[i]].UVRect;

				// Passed it along U?
				if (Candidate.Max.X + GMaterialCacheFieldFootprintRegionMergeGap < Region.UVRect.Min.X)
				{
					Active.RemoveAtSwap(i, EAllowShrinking::No);
					continue;
				}

				if (Target == INDEX_NONE && Candidate.ExpandBy(GMaterialCacheFieldFootprintRegionMergeGap).Intersect(Region.UVRect))
				{
					Target = Active[i];
				}
			}

			if (Target == INDEX_NONE)
			{
				Active.Add(Merged.Add(Region));
				continue;
			}

			Merged[Target].UVRect += Region.UVRect;
			Merged[Target].bCut   |= Region.bCut;
			bMerged = true;
		}

		Swap(InOutRegions, Merged);
	}
}

bool QueryMaterialCacheFieldFootprint(const FMaterialCacheFieldData& Field, const FBox& WorldBounds, FBox2f& OutUVRect, bool& bOutCut)
{
	bOutCut   = false;
	OutUVRect = FBox2f(ForceInit);

	TArray<FMaterialCacheFieldFootprintRegion> Regions;
	if (!CollectFootprintRegions(Field, WorldBounds, false, Regions))
	{
		return false;
	}

	for (const FMaterialCacheFieldFootprintRegion& Region : Regions)
	{
		OutUVRect += Region.UVRect;
		bOutCut   |= Region.bCut;
	}

	return OutUVRect.bIsValid;
}

bool QueryMaterialCacheFieldFootprintRegions(const FMaterialCacheFieldData& Field, const FBox& WorldBounds, bool bSplitRegions, TArray<FMaterialCacheFieldFootprintRegion>& OutRegions)
{
	OutRegions.Reset();

	if (!CollectFootprintRegions(Field, WorldBounds, bSplitRegions, OutRegions))
	{
		return false;
	}

	// Split? Merge only what overlaps or nearly touches
	if (bSplitRegions)
	{
		MergeFootprintRegions(OutRegions);
		return true;
	}

	FMaterialCacheFieldFootprintRegion Union;
	for (const FMaterialCacheFieldFootprintRegion& Region : OutRegions)
	{
		Union.UVRect += Region.UVRect;
		Union.bCut   |= Region.bCut;
	}

	OutRegions.Reset();
	OutRegions.Add(Union);

	return true;
}

bool QueryMaterialCacheFieldFootprintLeaves(const FMaterialCacheFieldData& Field, const FVector2f& UV, TArray<FBox>& OutWorldBoxes)
{
	OutWorldBoxes.Reset();

	if (!Field.Footprint.IsValid() || Field.Footprint->Nodes.IsEmpty())
	{
		return false;
	}

	const FMaterialCacheFieldFootprint& Footprint = *Field.Footprint;
	const FIntVector& Splits = Footprint.LeafSplits;

	TArray<FIntVector4, TInlineAllocator<64>> Stack;
	TArray<int32, TInlineAllocator<64>> StackNodes;
	Stack.Add(FIntVector4(0, 0, 0, 0));
	StackNodes.Add(0);

	while (!Stack.IsEmpty())
	{
		const FIntVector4 Entry     = Stack.Pop(EAllowShrinking::No);
		const int32       NodeIndex = StackNodes.Pop(EAllowShrinking::No);
		const FIntVector  Coord(Entry.X, Entry.Y, Entry.Z);
		const int32       Depth = Entry.W;
		const FMaterialCacheFieldFootprintNode& Node = Footprint.Nodes[NodeIndex];

		// UV outside the node?
		if (!DequantizeFootprintBox(Node).ExpandBy(GMaterialCacheFieldFootprintSeedUVSlack).IsInsideOrOn(UV))
		{
			continue;
		}

		const uint32 Mask = (Node.PackedChildren >> GMaterialCacheFieldFootprintMaskShift) & GMaterialCacheFieldFootprintMaskBits;

		// Nothing finer? World box of the node
		if (Mask == 0)
		{
			const FVector Size = FVector(1.0) / FVector(GetFootprintLevelDims(Splits, Depth));

			FBox& Box = OutWorldBoxes.Emplace_GetRef(ForceInit);
			for (int32 Corner = 0; Corner < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Corner)
			{
				const FVector Normalized = (FVector(Coord) + FVector(Corner & 1, (Corner >> 1) & 1, Corner >> 2)) * Size;
				Box += Field.LocalToWorld.TransformPosition(FVector(Field.Desc.Offset) + Normalized / FVector(Field.Desc.InvExtent));
			}

			continue;
		}

		const uint32 FirstChild = Node.PackedChildren & GMaterialCacheFieldFootprintChildMask;

		for (int32 Child = 0; Child < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Child)
		{
			if ((Mask & (1u << Child)) == 0)
			{
				continue;
			}

			const FIntVector ChildCoord = GetFootprintChildCoord(Splits, Depth, Coord, Child);
			Stack.Add(FIntVector4(ChildCoord.X, ChildCoord.Y, ChildCoord.Z, Depth + 1));
			StackNodes.Add(static_cast<int32>(FirstChild + FMath::CountBits(Mask & ((1u << Child) - 1u))));
		}
	}

	return !OutWorldBoxes.IsEmpty();
}

bool SerializeMaterialCacheFieldFootprint(FArchive& Ar, TSharedPtr<const FMaterialCacheFieldFootprint>& InOutFootprint)
{
	FIntVector Splits    = InOutFootprint.IsValid() ? InOutFootprint->LeafSplits : FIntVector::ZeroValue;
	int32      NodeCount = InOutFootprint.IsValid() ? InOutFootprint->Nodes.Num() : 0;
	Ar << Splits;
	Ar << NodeCount;

	if (!Ar.IsLoading())
	{
		if (NodeCount > 0)
		{
			Ar.Serialize(const_cast<FMaterialCacheFieldFootprintNode*>(InOutFootprint->Nodes.GetData()), NodeCount * sizeof(FMaterialCacheFieldFootprintNode));
		}

		return true;
	}

	if (NodeCount < 0 || static_cast<uint32>(NodeCount) > GMaterialCacheFieldFootprintMaxNodes)
	{
		Ar.SetError();
		return false;
	}

	TSharedPtr<FMaterialCacheFieldFootprint> Loaded = MakeShared<FMaterialCacheFieldFootprint>();
	Loaded->LeafSplits = Splits;
	Loaded->Nodes.SetNumUninitialized(NodeCount);
	Ar.Serialize(Loaded->Nodes.GetData(), NodeCount * sizeof(FMaterialCacheFieldFootprintNode));
	InOutFootprint = Loaded;

	return true;
}
