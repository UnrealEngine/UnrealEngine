// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoScene.h"
#include "Algo/Sort.h"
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
	OutEntry.VertexColors.Reset();
	OutEntry.Triangles.Reset();

	auto AddVertex = [&OutEntry](FVector2f InPoint, FLinearColor InColor)->int32
		{
			OutEntry.VertexColors.Add(InColor);
			return OutEntry.Vertices.Add(InPoint);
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
			.AddTriangle = AddTriangle,
		};

	Invoke(InBuildGeometry, GeometryBuilder, InScene, InPrimitiveIndex, InOptions);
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
	OutPrimitives.BuildGeometryFunctions.Empty(PrimitiveCount);
	OutPrimitives.HashGeometryFunctions.Empty(PrimitiveCount);
	OutPrimitives.GetSceneTransformFunctions.Empty(PrimitiveCount);

	auto AddPrimitives =
		[&OutPrimitives](const FDoodlePrimitiveDescs& InDescs
			, FGeometryPrimitives::FBuildGeometry InBuildGeometry
			, FGeometryPrimitives::FHashGeometry InHashGeometry
			, FGeometryPrimitives::FGetSceneTransform InGetSceneTransform)
		{
			OutPrimitives.DrawOrders.Append(InDescs.GetDrawOrders());
			OutPrimitives.Ids.Append(InDescs.GetPrimitiveIds());

			for (int32 PrimitiveIndex = 0; PrimitiveIndex < InDescs.Num(); ++PrimitiveIndex)
			{
				OutPrimitives.Indices.Add(PrimitiveIndex);
				OutPrimitives.BuildGeometryFunctions.Add(InBuildGeometry);
				OutPrimitives.HashGeometryFunctions.Add(InHashGeometry);
				OutPrimitives.GetSceneTransformFunctions.Add(InGetSceneTransform);
			}
		};

	// Lines
	AddPrimitives(InScene.Lines.GetDescs(),
		[](const FGeometryBuilder& InBuilder, const FDoodleScene& InScene, int32 InIndex, FGeometryOptions InOptions)
		{
			BuildGeometry(InBuilder, InScene.Lines, InIndex, InOptions);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return HashGeometry(InScene.Lines, InIndex);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return InScene.Lines.GetSceneTransform(InIndex);
		});

	// Free Lines
	AddPrimitives(InScene.FreeLines.GetDescs(),
		[](const FGeometryBuilder& InBuilder, const FDoodleScene& InScene, int32 InIndex, FGeometryOptions InOptions)
		{
			BuildGeometry(InBuilder, InScene.FreeLines, InIndex, InOptions);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return HashGeometry(InScene.FreeLines, InIndex);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return InScene.FreeLines.GetSceneTransform(InIndex);
		});

	// Lassos
	AddPrimitives(InScene.Lassos.GetDescs(),
		[](const FGeometryBuilder& InBuilder, const FDoodleScene& InScene, int32 InIndex, FGeometryOptions InOptions)
		{
			BuildGeometry(InBuilder, InScene.Lassos, InIndex, InOptions);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return HashGeometry(InScene.Lassos, InIndex);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return InScene.Lassos.GetSceneTransform(InIndex);
		});

	// Ellipses
	AddPrimitives(InScene.Ellipses.GetDescs(),
		[](const FGeometryBuilder& InBuilder, const FDoodleScene& InScene, int32 InIndex, FGeometryOptions InOptions)
		{
			BuildGeometry(InBuilder, InScene.Ellipses, InIndex, InOptions);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return HashGeometry(InScene.Ellipses, InIndex);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return InScene.Ellipses.GetSceneTransform(InIndex);
		});

	// Rectangles
	AddPrimitives(InScene.Rectangles.GetDescs(),
		[](const FGeometryBuilder& InBuilder, const FDoodleScene& InScene, int32 InIndex, FGeometryOptions InOptions)
		{
			BuildGeometry(InBuilder, InScene.Rectangles, InIndex, InOptions);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return HashGeometry(InScene.Rectangles, InIndex);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return InScene.Rectangles.GetSceneTransform(InIndex);
		});

	// Triangles
	AddPrimitives(InScene.Triangles.GetDescs(),
		[](const FGeometryBuilder& InBuilder, const FDoodleScene& InScene, int32 InIndex, FGeometryOptions InOptions)
		{
			BuildGeometry(InBuilder, InScene.Triangles, InIndex, InOptions);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return HashGeometry(InScene.Triangles, InIndex);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return InScene.Triangles.GetSceneTransform(InIndex);
		});

	// Arrows
	AddPrimitives(InScene.Arrows.GetDescs(),
		[](const FGeometryBuilder& InBuilder, const FDoodleScene& InScene, int32 InIndex, FGeometryOptions InOptions)
		{
			BuildGeometry(InBuilder, InScene.Arrows, InIndex, InOptions);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return HashGeometry(InScene.Arrows, InIndex);
		},
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return InScene.Arrows.GetSceneTransform(InIndex);
		});

	TArray<int32> OriginalOrder;
	OriginalOrder.Reserve(PrimitiveCount);
	for (int32 Index = 0; Index < PrimitiveCount; ++Index)
	{
		OriginalOrder.Add(Index);
	}

	// Stable Sort Primitives SOA
	Algo::SortBy(UE::Zip(OutPrimitives.DrawOrders, OriginalOrder, OutPrimitives.Indices, OutPrimitives.Ids, OutPrimitives.BuildGeometryFunctions, OutPrimitives.HashGeometryFunctions, OutPrimitives.GetSceneTransformFunctions),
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
	const int32 PrimitiveCount = InPrimitives.Num();

	if (!ensure(InPrimitives.Ids.Num() == PrimitiveCount
		&& InPrimitives.BuildGeometryFunctions.Num() == PrimitiveCount
		&& InPrimitives.HashGeometryFunctions.Num() == PrimitiveCount
		&& InPrimitives.GetSceneTransformFunctions.Num() == PrimitiveCount))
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

	int32 TotalVertexCount = 0;
	int32 TotalTriangleCount = 0;
	int32 SearchStart = 0;

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		const int32 SourceIndex = InPrimitives.Indices[PrimitiveIndex];
		const uint32 GeometryHash = Invoke(InPrimitives.HashGeometryFunctions[PrimitiveIndex], InScene, SourceIndex);

		FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];

		const int32 PreviousIndex = Private::FindIndexWithId(PreviousIds, InPrimitives.Ids[PrimitiveIndex], SearchStart);
		if (PreviousIndex != INDEX_NONE && PreviousEntries[PreviousIndex].GeometryHash == GeometryHash)
		{
			Entry = MoveTemp(PreviousEntries[PreviousIndex]);
		}
		else
		{
			Entry.GeometryHash = GeometryHash;
			Private::BuildPrimitiveGeometry(Entry, InPrimitives.BuildGeometryFunctions[PrimitiveIndex], InScene, SourceIndex, InOptions);
		}

		TotalVertexCount += Entry.Vertices.Num();
		TotalTriangleCount += Entry.Triangles.Num();
	}

	OutGeometryScene.Vertices.Reset(TotalVertexCount);
	OutGeometryScene.VertexColors.Reset(TotalVertexCount);
	OutGeometryScene.Triangles.Reset(TotalTriangleCount);
	OutGeometryScene.PrimitiveTriangleStarts.SetNum(PrimitiveCount, EAllowShrinking::Yes);
	OutGeometryScene.PrimitiveVertexStarts.SetNum(PrimitiveCount, EAllowShrinking::Yes);
	OutGeometryScene.PrimitiveBoundingBoxes.SetNum(PrimitiveCount, EAllowShrinking::Yes);

	// Pass 1: Scene transform vertices and add them to the geometry scene
	for (const auto& [Entry, Index, GetSceneTransformFunction, VertexStart] : UE::Zip(AsConst(InOutCache.Entries), AsConst(InPrimitives.Indices), AsConst(InPrimitives.GetSceneTransformFunctions), OutGeometryScene.PrimitiveVertexStarts))
	{
		VertexStart = OutGeometryScene.Vertices.Num();

		const FPrimitiveSceneTransform SceneTransform = Invoke(GetSceneTransformFunction, InScene, Index);
		for (const FVector2f& Vertex : Entry.Vertices)
		{
			OutGeometryScene.Vertices.Add(SceneTransform.TransformPoint(Vertex));
		}
		OutGeometryScene.VertexColors.Append(Entry.VertexColors);
	}

	// Pass 2: Build bounding boxes from the vertices
	int32 VertexOffset = 0;
	for (const auto& [Entry, BoundingBox] : UE::Zip(AsConst(InOutCache.Entries), OutGeometryScene.PrimitiveBoundingBoxes))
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

void ForEachOverlappingPrimitive(const FGeometryScene& InGeometryScene, const FGeometryPrimitives& InPrimitives, const FBox2f& InBox, TFunctionRef<bool(const FGuid&)> InFunc)
{
	if (!InBox.bIsValid)
	{
		return;
	}

	const TConstArrayView<FBox2f> BoundingBoxes = InGeometryScene.PrimitiveBoundingBoxes;
	const TConstArrayView<int32> TriangleStarts = InGeometryScene.PrimitiveTriangleStarts;
	const TConstArrayView<FVector2f> Vertices = InGeometryScene.Vertices;
	const TConstArrayView<FGeometryScene::FTriangle> Triangles = InGeometryScene.Triangles;

	// BoundingBoxes, TriangleStarts and Ids should have matching count (as each index corresponds to a primitive)
	if (!ensure(BoundingBoxes.Num() == InPrimitives.Ids.Num() && TriangleStarts.Num() == InPrimitives.Ids.Num()))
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

		const int32 TriangleStart = TriangleStarts[PrimitiveIndex];
		const int32 TriangleEnd = TriangleStarts.IsValidIndex(PrimitiveIndex + 1) ? TriangleStarts[PrimitiveIndex + 1] : Triangles.Num();

		for (const FGeometryScene::FTriangle& Triangle : Triangles.Slice(TriangleStart, TriangleEnd - TriangleStart))
		{
			Intersection.SetTriangle(UE::Geometry::FTriangle2f(Vertices[Triangle.A], Vertices[Triangle.B], Vertices[Triangle.C]));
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
