// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCache/MaterialCacheFieldFootprint.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldEncoding.h"
#include "Serialization/Archive.h"

static constexpr float GMaterialCacheFieldFootprintRegionMergeGap = 1.0f / 256.0f;
static constexpr float GMaterialCacheFieldFootprintSeedUVSlack = 1.0f / 4096.0f;

static FBox2f DequantizeFootprintBox(const FMaterialCacheFieldFootprintNode& Node)
{
	const float Scale = 1.0f / static_cast<float>(MATERIAL_CACHE_FIELD_SENTINEL);

	return FBox2f(UE::MaterialCacheField::UnpackFootprintUV(Node.PackedMin) * Scale, UE::MaterialCacheField::UnpackFootprintUV(Node.PackedMax) * Scale);
}

static bool CollectFootprintRegions(const FMaterialCacheFieldData& Field, const FBox& WorldBounds, bool bSplitRegions, TArray<FMaterialCacheFieldFootprintRegion>& OutRegions)
{
	if (!Field.Footprint.IsValid() || Field.Footprint->Nodes.IsEmpty() || !WorldBounds.IsValid)
	{
		return false;
	}

	const FMaterialCacheFieldFootprint& Footprint = *Field.Footprint;
	const FIntVector& Splits   = Footprint.LeafSplits;
	const FIntVector  LeafDims = UE::MaterialCacheField::GetFootprintLevelDims(Splits, Splits.GetMax());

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

			const FIntVector ChildCoord = UE::MaterialCacheField::GetFootprintChildCoord(Splits, Depth, Coord, Child);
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
			const FVector Size = FVector(1.0) / FVector(UE::MaterialCacheField::GetFootprintLevelDims(Splits, Depth));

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

			const FIntVector ChildCoord = UE::MaterialCacheField::GetFootprintChildCoord(Splits, Depth, Coord, Child);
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
