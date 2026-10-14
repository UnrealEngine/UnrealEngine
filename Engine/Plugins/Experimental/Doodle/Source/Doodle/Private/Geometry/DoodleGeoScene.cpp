// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoScene.h"
#include "Algo/Sort.h"
#include "Async/ParallelFor.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "Geometry/DoodleGeoArrow.h"
#include "Geometry/DoodleGeoEllipse.h"
#include "Geometry/DoodleGeoFreeLine.h"
#include "Geometry/DoodleGeoLasso.h"
#include "Geometry/DoodleGeoLine.h"
#include "Geometry/DoodleGeoRectangle.h"
#include "Geometry/DoodleGeoTriangle.h"
#include "Intersection/IntrTriangle2AxisAlignedBox2.h"
#include "Math/Box2D.h"
#include "Misc/Zip.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Builds one primitive's geometry into a cache entry, indexed from zero rather than from where it lands in a scene */
void BuildPrimitiveGeometry(FGeometryPrimitiveCache& OutEntry, FGeometryPrimitives::FBuildGeometry InBuildGeometry, const FDoodleScene& InScene, int32 InPrimitiveIndex, const FGeometryOptions& InOptions)
{
	OutEntry.Vertices.Reset();
	OutEntry.Triangles.Reset();

	// A single boundary splits the vertices while there are only two groups. A third would need a start of its own.
	static_assert(static_cast<uint8>(EVertexGroup::MAX) == 2, "FGeometryPrimitiveCache::FillVertexStart only splits a Stroke run from a Fill run");

	EVertexGroup CurrentGroup = EVertexGroup::Stroke;
	int32 FillVertexStart = INDEX_NONE;

	auto AddVertex = [&OutEntry](FVector2f InPoint)->int32
		{
			return OutEntry.Vertices.Add(InPoint);
		};

	auto SetVertexGroup = [&OutEntry, &CurrentGroup, &FillVertexStart](EVertexGroup InGroup)
		{
			if (!ensureMsgf(InGroup >= CurrentGroup && InGroup < EVertexGroup::MAX, TEXT("Primitive wrongly went back to an earlier vertex group. Fix it so that groups are selected in EVertexGroup order. See FGeometryBuilder::SetVertexGroup.")))
			{
				return;
			}

			CurrentGroup = InGroup;
			if (InGroup == EVertexGroup::Fill && FillVertexStart == INDEX_NONE)
			{
				FillVertexStart = OutEntry.Vertices.Num();
			}
		};

	auto AddTriangle = [&OutEntry](int32 Index0, int32 Index1, int32 Index2)
		{
			OutEntry.Triangles.Add(FGeometryScene::FTriangle
				{
					.A = Index0,
					.B = Index1,
					.C = Index2,
				});
		};

	const FGeometryBuilder GeometryBuilder
		{
			.AddVertex = AddVertex,
			.SetVertexGroup = SetVertexGroup,
			.AddTriangle = AddTriangle,
		};

	Invoke(InBuildGeometry, GeometryBuilder, InScene, InPrimitiveIndex, InOptions);
	OutEntry.FillVertexStart = FillVertexStart == INDEX_NONE ? OutEntry.Vertices.Num() : FillVertexStart; //-V547
	OutEntry.Vertices.Shrink();
	OutEntry.Triangles.Shrink();
}

/**
 * Finds the index matching the given id, or INDEX_NONE if not found.
 * @param InIds container of ids to search from.
 * @param InId the id to search.
 * @param InOutSearchStart index to start the search from. If id is found, this will return one past the found index.
 */
int32 FindIndexWithId(TConstArrayView<FGuid> InIds, const FGuid& InId, int32& InOutSearchStart)
{
	// Iterate from SearchStart to End
	for (int32 Index = InOutSearchStart; Index < InIds.Num(); ++Index)
	{
		if (InIds[Index] == InId)
		{
			InOutSearchStart = Index + 1;
			return Index;
		}
	}

	return INDEX_NONE;
}

/** Gets the bounding box of the given box once transformed */
FBox2f TransformBox(const FTransform2f& InTransform, const FBox2f& InBox)
{
	if (!InBox.bIsValid)
	{
		return InBox;
	}

	FBox2f Box(ForceInit);
	Box += InTransform.TransformPoint(InBox.Min);
	Box += InTransform.TransformPoint(InBox.Max);
	Box += InTransform.TransformPoint(FVector2f(InBox.Min.X, InBox.Max.Y));
	Box += InTransform.TransformPoint(FVector2f(InBox.Max.X, InBox.Min.Y));
	return Box;
}

/**
 * Registers the geometry functions of one primitive type and appends every primitive that type holds.
 * @tparam InPrimitives the FDoodleScene member holding the primitives of this type. Picks the geometry function overloads the type uses.
 */
template<auto InPrimitives>
void AddPrimitives(FGeometryPrimitives& OutPrimitives, EGeometryPrimitiveType InType, const FDoodleScene& InScene)
{
	const uint32 TypeIndex = static_cast<uint32>(InType);

	OutPrimitives.BuildGeometryFunctions[TypeIndex] =
		[](const FGeometryBuilder& InBuilder, const FDoodleScene& InScene, int32 InIndex, FGeometryOptions InOptions)
		{
			BuildGeometry(InBuilder, InScene.*InPrimitives, InIndex, InOptions);
		};

	OutPrimitives.HashGeometryFunctions[TypeIndex] =
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return HashGeometry(InScene.*InPrimitives, InIndex);
		};

	OutPrimitives.GetSceneTransformFunctions[TypeIndex] =
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return (InScene.*InPrimitives).GetSceneTransform(InIndex);
		};

	OutPrimitives.GetVertexColorsFunctions[TypeIndex] =
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return GetVertexColors(InScene.*InPrimitives, InIndex);
		};

	const FDoodlePrimitiveDescs& Descs = (InScene.*InPrimitives).GetDescs();
	OutPrimitives.DrawOrders.Append(Descs.GetDrawOrders());
	OutPrimitives.Ids.Append(Descs.GetPrimitiveIds());

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < Descs.Num(); ++PrimitiveIndex)
	{
		OutPrimitives.Indices.Add(PrimitiveIndex);
		OutPrimitives.Types.Add(InType);
	}
}

} // Anonymous namespace
} // Private

FGeometrySize GetSceneGeometrySize(const FDoodleScene& InScene, const FGeometryOptions& InOptions)
{
	FGeometrySize GeometrySize;
	GeometrySize.Accumulate(GetGeometrySize(InScene.Lines, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.FreeLines, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Lassos, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Ellipses, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Rectangles, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Triangles, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Arrows, InOptions));
	return GeometrySize;
}

void GatherGeometryScenePrimitives(FGeometryPrimitives& OutPrimitives, const FDoodleScene& InScene)
{
	const int32 PrimitiveCount = GetPrimitiveCount(InScene);

	OutPrimitives.Indices.Empty(PrimitiveCount);
	OutPrimitives.Ids.Empty(PrimitiveCount);
	OutPrimitives.DrawOrders.Empty(PrimitiveCount);
	OutPrimitives.Types.Empty(PrimitiveCount);

	static_assert(static_cast<uint32>(EGeometryPrimitiveType::MAX) == 7, "Add the new primitive type below");
	Private::AddPrimitives<&FDoodleScene::Lines>     (OutPrimitives, EGeometryPrimitiveType::Lines     , InScene);
	Private::AddPrimitives<&FDoodleScene::FreeLines> (OutPrimitives, EGeometryPrimitiveType::FreeLines , InScene);
	Private::AddPrimitives<&FDoodleScene::Lassos>    (OutPrimitives, EGeometryPrimitiveType::Lassos    , InScene);
	Private::AddPrimitives<&FDoodleScene::Ellipses>  (OutPrimitives, EGeometryPrimitiveType::Ellipses  , InScene);
	Private::AddPrimitives<&FDoodleScene::Rectangles>(OutPrimitives, EGeometryPrimitiveType::Rectangles, InScene);
	Private::AddPrimitives<&FDoodleScene::Triangles> (OutPrimitives, EGeometryPrimitiveType::Triangles , InScene);
	Private::AddPrimitives<&FDoodleScene::Arrows>    (OutPrimitives, EGeometryPrimitiveType::Arrows    , InScene);

	TArray<int32> OriginalOrder;
	OriginalOrder.Reserve(PrimitiveCount);
	for (int32 Index = 0; Index < PrimitiveCount; ++Index)
	{
		OriginalOrder.Add(Index);
	}

	// Stable Sort Primitives SOA
	Algo::SortBy(UE::Zip(OutPrimitives.DrawOrders, OriginalOrder, OutPrimitives.Indices, OutPrimitives.Ids, OutPrimitives.Types),
		[](const auto& InZip)
		{
			// Form a subset tuple of only the elements used to sort (in order of sort priority).
			// Sort by DrawOrder then by OriginalOrder to keep sorting stable.
			return MakeTuple(InZip.template Get<0>(), InZip.template Get<1>());
		});
}

void BuildGeometryScene(FGeometryScene& OutGeometryScene, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene, const FGeometryOptions& InOptions)
{
	FGeometryCache Cache;
	BuildGeometryScene(OutGeometryScene, Cache, InPrimitives, InScene, InOptions);
}

void BuildGeometryScene(FGeometryScene& OutGeometryScene, FGeometryCache& InOutCache, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene, const FGeometryOptions& InOptions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::BuildGeometryScene);

	const int32 PrimitiveCount = InPrimitives.Num();

	if (!ensure(InPrimitives.Ids.Num() == PrimitiveCount && InPrimitives.Types.Num() == PrimitiveCount))
	{
		return;
	}

	// Options was changed. Invalidate the entire geometry cache.
	if (!InOutCache.Options.Equals(InOptions))
	{
		InOutCache.Ids.Reset();
		InOutCache.Entries.Reset();
		InOutCache.Options = InOptions;
	}

	// Anything the scene no longer draws is never looked up below, and goes away with the previous entries
	const TArray<FGuid> PreviousIds = MoveTemp(InOutCache.Ids);
	TArray<FGeometryPrimitiveCache> PreviousEntries = MoveTemp(InOutCache.Entries);

	InOutCache.Ids = InPrimitives.Ids;
	InOutCache.Entries.SetNum(PrimitiveCount);

	TArray<int32> PreviousIndices;
	PreviousIndices.SetNum(PrimitiveCount);
	{
		int32 SearchStart = 0;
		for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
		{
			PreviousIndices[PrimitiveIndex] = Private::FindIndexWithId(PreviousIds, InPrimitives.Ids[PrimitiveIndex], SearchStart);
		}
	}

	TArray<uint32> GeometryHashes;
	GeometryHashes.SetNum(PrimitiveCount);

	// Balanced ParallelFor as Hashing functions should be relatively fast and have roughly similar computation times
	ParallelFor(TEXT("UE::Doodle::HashGeometryScene"), PrimitiveCount, /*MinBatchSize*/32,
		[&GeometryHashes, &InPrimitives, &InScene](int32 InPrimitiveIndex)
		{
			const int32 SourceIndex = InPrimitives.Indices[InPrimitiveIndex];
			GeometryHashes[InPrimitiveIndex] = Invoke(InPrimitives.GetHashGeometryFunction(InPrimitiveIndex), InScene, SourceIndex);
		});

	TArray<int32> RebuildIndices;
	RebuildIndices.Reserve(PrimitiveCount);

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
		const uint32 GeometryHash = GeometryHashes[PrimitiveIndex];
		const int32 PreviousIndex = PreviousIndices[PrimitiveIndex];

		if (PreviousIndex != INDEX_NONE && PreviousEntries[PreviousIndex].GeometryHash == GeometryHash)
		{
			Entry = MoveTemp(PreviousEntries[PreviousIndex]);
		}
		else
		{
			Entry.GeometryHash = GeometryHash;
			RebuildIndices.Add(PrimitiveIndex);
		}
	}

	// Rebuild Geometry Scene in parallel. Unbalanced as geometry builds have highly variable computation times.
	ParallelFor(TEXT("UE::Doodle::BuildGeometryPrimitives"), RebuildIndices.Num(), /*MinBatchSize*/1,
		[&InOutCache, &RebuildIndices, &InPrimitives, &InScene, &InOptions](int32 InRebuildIndex)
		{
			const int32 PrimitiveIndex = RebuildIndices[InRebuildIndex];
			const int32 SourceIndex = InPrimitives.Indices[PrimitiveIndex];
			Private::BuildPrimitiveGeometry(InOutCache.Entries[PrimitiveIndex], InPrimitives.GetBuildGeometryFunction(PrimitiveIndex), InScene, SourceIndex, InOptions);
		}
		, EParallelForFlags::Unbalanced);

	int32 TotalVertexCount = 0;
	int32 TotalTriangleCount = 0;
	for (const FGeometryPrimitiveCache& Entry : InOutCache.Entries)
	{
		TotalVertexCount += Entry.Vertices.Num();
		TotalTriangleCount += Entry.Triangles.Num();
	}

	OutGeometryScene.Vertices.Reset(TotalVertexCount);
	OutGeometryScene.VertexColors.Reset(TotalVertexCount);
	OutGeometryScene.Triangles.Reset(TotalTriangleCount);
	OutGeometryScene.PrimitiveTriangleStarts.SetNum(PrimitiveCount, EAllowShrinking::Yes);
	OutGeometryScene.PrimitiveVertexStarts.SetNum(PrimitiveCount, EAllowShrinking::Yes);
	OutGeometryScene.PrimitiveLocalBoundingBoxes.SetNum(PrimitiveCount, EAllowShrinking::Yes);

	// Pass 1: Add the vertices to the geometry scene, resolving their group ranges and colors
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		const FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
		const int32 VertexStart = OutGeometryScene.Vertices.Num();
		OutGeometryScene.PrimitiveVertexStarts[PrimitiveIndex] = VertexStart;

		const int32 SourceIndex = InPrimitives.Indices[PrimitiveIndex];

		OutGeometryScene.Vertices.Append(Entry.Vertices);

		// Vertex Groups
		{
			// An entry that was never built has no fill run rather than a fill run at INDEX_NONE.
			const int32 FillVertexStart = Entry.FillVertexStart == INDEX_NONE
				? Entry.Vertices.Num()
				: FMath::Clamp(Entry.FillVertexStart, 0, Entry.Vertices.Num());

			const FVertexColors VertexColors = Invoke(InPrimitives.GetVertexColorsFunction(PrimitiveIndex), InScene, SourceIndex);

			for (int32 VertexIndex = 0; VertexIndex < FillVertexStart; ++VertexIndex)
			{
				OutGeometryScene.VertexColors.Add(VertexColors.Stroke);
			}
			for (int32 VertexIndex = FillVertexStart; VertexIndex < Entry.Vertices.Num(); ++VertexIndex)
			{
				OutGeometryScene.VertexColors.Add(VertexColors.Fill);
			}
		}
	}

	// Pass 2: Build bounding boxes from the vertices
	int32 VertexOffset = 0;
	for (const auto& [Entry, BoundingBox] : UE::Zip(AsConst(InOutCache.Entries), OutGeometryScene.PrimitiveLocalBoundingBoxes))
	{
		BoundingBox = FBox2f(ForceInit);
		const int32 VertexEnd = VertexOffset + Entry.Vertices.Num();
		for (int32 VertexIndex = VertexOffset; VertexIndex < VertexEnd; ++VertexIndex)
		{
			BoundingBox += OutGeometryScene.Vertices[VertexIndex];
		}
		VertexOffset = VertexEnd;
	}

	// Pass 3: Append the triangles, offsetting their indices to where the primitive's vertices landed
	VertexOffset = 0;
	for (const auto& [Entry, TriangleStart] : UE::Zip(AsConst(InOutCache.Entries), OutGeometryScene.PrimitiveTriangleStarts))
	{
		TriangleStart = OutGeometryScene.Triangles.Num();
		for (const FGeometryScene::FTriangle& Triangle : Entry.Triangles)
		{
			OutGeometryScene.Triangles.Add(FGeometryScene::FTriangle
				{
					.A = Triangle.A + VertexOffset,
					.B = Triangle.B + VertexOffset,
					.C = Triangle.C + VertexOffset,
				});
		}
		VertexOffset += Entry.Vertices.Num();
	}
}

void PlaceGeometryScenePrimitives(FGeometryScenePlacement& OutPlacement, const FGeometryScene& InGeometryScene, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::PlaceGeometryScenePrimitives);

	const int32 PrimitiveCount = InPrimitives.Num();

	OutPlacement.PrimitiveTransforms.Reset(PrimitiveCount);
	OutPlacement.PrimitiveBoundingBoxes.Reset(PrimitiveCount);

	if (!ensure(InGeometryScene.PrimitiveLocalBoundingBoxes.Num() == PrimitiveCount))
	{
		return;
	}

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		const int32 SourceIndex = InPrimitives.Indices[PrimitiveIndex];
		const FTransform2f Transform = Invoke(InPrimitives.GetSceneTransformFunction(PrimitiveIndex), InScene, SourceIndex).ToTransform2f();

		OutPlacement.PrimitiveTransforms.Add(Transform);
		OutPlacement.PrimitiveBoundingBoxes.Add(Private::TransformBox(Transform, InGeometryScene.PrimitiveLocalBoundingBoxes[PrimitiveIndex]));
	}
}

void ForEachOverlappingPrimitive(const FGeometryScene& InGeometryScene, const FGeometryScenePlacement& InPlacement, const FGeometryPrimitives& InPrimitives, const FBox2f& InBox, TFunctionRef<bool(const FGuid&)> InFunc)
{
	if (!InBox.bIsValid)
	{
		return;
	}

	const TConstArrayView<FBox2f> BoundingBoxes = InPlacement.PrimitiveBoundingBoxes;
	const TConstArrayView<FTransform2f> Transforms = InPlacement.PrimitiveTransforms;
	const TConstArrayView<int32> TriangleStarts = InGeometryScene.PrimitiveTriangleStarts;
	const TConstArrayView<FVector2f> Vertices = InGeometryScene.Vertices;
	const TConstArrayView<FGeometryScene::FTriangle> Triangles = InGeometryScene.Triangles;

	// BoundingBoxes, Transforms, TriangleStarts and Ids should have matching count (as each index corresponds to a primitive)
	if (!ensure(BoundingBoxes.Num() == InPrimitives.Ids.Num() && Transforms.Num() == InPrimitives.Ids.Num() && TriangleStarts.Num() == InPrimitives.Ids.Num()))
	{
		return;
	}

	UE::Geometry::FIntrTriangle2AxisAlignedBox2f Intersection;
	Intersection.SetBox(UE::Geometry::FAxisAlignedBox2f(InBox));
	Intersection.SetTriangleOriented(false);

	for (int32 PrimitiveIndex = BoundingBoxes.Num() - 1; PrimitiveIndex >= 0; --PrimitiveIndex)
	{
		// Skip primitives whose bounding box is invalid or outside the given test box
		const FBox2f& BoundingBox = BoundingBoxes[PrimitiveIndex];
		if (!BoundingBox.bIsValid || !BoundingBox.Intersect(InBox))
		{
			continue;
		}

		const FTransform2f& Transform = Transforms[PrimitiveIndex];
		const int32 TriangleStart = TriangleStarts[PrimitiveIndex];
		const int32 TriangleEnd = TriangleStarts.IsValidIndex(PrimitiveIndex + 1) ? TriangleStarts[PrimitiveIndex + 1] : Triangles.Num();

		for (const FGeometryScene::FTriangle& Triangle : Triangles.Slice(TriangleStart, TriangleEnd - TriangleStart))
		{
			Intersection.SetTriangle(UE::Geometry::FTriangle2f(Transform.TransformPoint(Vertices[Triangle.A])
				, Transform.TransformPoint(Vertices[Triangle.B])
				, Transform.TransformPoint(Vertices[Triangle.C])));
			if (Intersection.Test())
			{
				if (!InFunc(InPrimitives.Ids[PrimitiveIndex]))
				{
					return;
				}
				break; // found one overlapping triangle. Move to the next primitive
			}
		}
	}
}

} // UE::Doodle
