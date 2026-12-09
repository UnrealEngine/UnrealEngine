// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Algo/BinarySearch.h"
#include "Containers/ArrayView.h"
#include "Containers/StaticArray.h"
#include "DoodleGeo.h"
#include "DoodleGeoOverlap.h"
#include "DoodleScene.h"
#include "DoodleUtils.h"
#include "Erasers/DoodleEraserDesc.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/MathFwd.h"
#include "Math/TransformCalculus2D.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Guid.h"
#include "Primitives/DoodleSceneTransform.h"
#include "Templates/SharedPointer.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FDoodleScene;
struct FViewTransform;

/** All the types of primitives in a Doodle scene. */
enum class EGeometryPrimitiveType : uint8
{
	Lines,
	FreeLines,
	Lassos,
	Ellipses,
	Rectangles,
	Triangles,
	Arrows,

	MAX
};

struct FGeometryPrimitives
{
	int32 Num() const
	{
		return Indices.Num();
	}

	bool IsEmpty() const
	{
		return Indices.IsEmpty();
	}

	using FBuildGeometry = void(*)(const FGeometryBuilder&, const FDoodleScene& InScene, int32 InPrimitiveIndex, FGeometryOptions InOptions);

	/** Hashes everything the matching FBuildGeometry reads, so that a rebuild can tell whether it would differ */
	using FHashGeometry = uint32(*)(const FDoodleScene& InScene, int32 InPrimitiveIndex);

	/**
	 * Gets the scene transforms that place the geometry of the primitives of one type.
	 * FBuildGeometry and FHashGeometry must not read them.
	 */
	using FGetSceneTransforms = const FDoodleSceneTransforms&(*)(const FDoodleScene& InScene);

	/** Reads the colors of a primitive for each vertex group */
	using FGetVertexColors = FVertexColors(*)(const FDoodleScene& InScene, int32 InPrimitiveIndex);

	/** Holds one function per EGeometryPrimitiveType, so that primitives of the same type share an entry */
	template<typename InFunctionType>
	using TFunctionTable = TStaticArray<InFunctionType, static_cast<uint32>(EGeometryPrimitiveType::MAX)>;

	/** Gets the function that builds the geometry of the primitive at the given index */
	FBuildGeometry GetBuildGeometryFunction(int32 InPrimitiveIndex) const
	{
		return BuildGeometryFunctions[static_cast<uint32>(Types[InPrimitiveIndex])];
	}

	/** Gets the function that hashes the geometry of the primitive at the given index */
	FHashGeometry GetHashGeometryFunction(int32 InPrimitiveIndex) const
	{
		return HashGeometryFunctions[static_cast<uint32>(Types[InPrimitiveIndex])];
	}

	/** Gets the function that gets the scene transforms of the primitives of the same type as the primitive at the given index */
	FGetSceneTransforms GetSceneTransformsFunction(int32 InPrimitiveIndex) const
	{
		return GetSceneTransformsFunctions[static_cast<uint32>(Types[InPrimitiveIndex])];
	}

	/** Gets the function that reads the colors of the primitive at the given index */
	FGetVertexColors GetVertexColorsFunction(int32 InPrimitiveIndex) const
	{
		return GetVertexColorsFunctions[static_cast<uint32>(Types[InPrimitiveIndex])];
	}

	/** All the index primitives available */
	TArray<int32> Indices;

	/** Identifiers for the primitives. Matches with PrimitiveIds in FDoodlePrimitiveDescs */
	TArray<FGuid> Ids;

	/** Draw orders of the primitives. This is the primary sorting method */
	TArray<uint32> DrawOrders;

	/** Type of each primitive, selecting which entry of the function tables below applies to it */
	TArray<EGeometryPrimitiveType> Types;

	/** Pointers to functions to build the geometry */
	TFunctionTable<FBuildGeometry> BuildGeometryFunctions{};

	/** Pointers to functions to hash the geometry. Used to determine whether geometry data has changed. */
	TFunctionTable<FHashGeometry> HashGeometryFunctions{};

	/** Pointers to functions to get the scene transforms placing the built geometry */
	TFunctionTable<FGetSceneTransforms> GetSceneTransformsFunctions{};

	/** Pointers to functions to read the colors the built geometry's vertex roles resolve to */
	TFunctionTable<FGetVertexColors> GetVertexColorsFunctions{};
};

/** One point of an eraser's path or area, in its primitive's own space */
struct FGeometryErasePoint
{
	FVector2f Position = FVector2f::ZeroVector;

	/** Half the width of the eraser at the point. For a box corner it is the fade depth, and for a triangle corner it is zero. */
	float Radius = 0.f;

	/** Index of the point's stroke in the strokes of the erase data */
	int32 Stroke = 0;
};

/**
 * Erase data of one primitive. It holds the paths and areas of its erasers, and a grid of cells over its geometry.
 * Each cell lists the parts of the erasers that reach it.
 */
struct FGeometryPrimitiveErase
{
	/** Marks a cell that is erased all over, by one eraser or by several together. Such a cell lists no entries. */
	static constexpr uint32 ErasedCell = 1u << 31;

	/** Kind of an entry that is a segment of a path, given as the index in Points of its start. The segment ends at the next point. */
	static constexpr int32 SegmentEntry = 0;

	/** Marks an entry that is the index in Points of a box's min corner. The max corner is the next point. */
	static constexpr int32 BoxEntry = 1 << 27;

	/** Marks an entry that is the index in Points of a triangle's first point. The triangle's other points follow it. */
	static constexpr int32 TriangleEntry = 1 << 28;

	/** Marks an entry that is the index in Strokes of a stroke whose area covers all of the cell */
	static constexpr int32 CoverEntry = 1 << 29;

	/** Mask of the bits that hold the kind of an entry */
	static constexpr int32 EntryKinds = BoxEntry | TriangleEntry | CoverEntry;

	/** Points of the primitive's erasers, near its geometry */
	TArray<FGeometryErasePoint> Points;

	/** Tip of each of the primitive's eraser strokes */
	TArray<FEraserTip> Strokes;

	/** Corner of the first cell */
	FVector2f Origin = FVector2f::ZeroVector;

	/** Length of a cell's side */
	float CellSize = 1.f;

	/** Number of cells along each axis */
	int32 Width = 0;
	int32 Height = 0;

	/** First entry of each cell, row by row. ErasedCell marks a cell that is erased all over. One extra start ends the last cell. */
	TArray<uint32> CellStarts;

	/** Entries of the cells, row by row. Each holds its kind in the EntryKinds bits and a point or stroke index in the other bits. */
	TArray<int32> Entries;

	/** Gets the kind bits of the given entry */
	static int32 GetEntryKind(int32 InEntry)
	{
		return InEntry & EntryKinds;
	}

	/** Gets the point or stroke index the given entry holds */
	static int32 GetEntryIndex(int32 InEntry)
	{
		return InEntry & ~EntryKinds;
	}

	/** Gets the index in Strokes of the given entry's stroke */
	int32 GetEntryStroke(int32 InEntry) const
	{
		const int32 Index = GetEntryIndex(InEntry);
		if (GetEntryKind(InEntry) == CoverEntry)
		{
			return Index;
		}
		return Points[Index].Stroke;
	}

	/** Gets the index of the cell at the given point, in the primitive's own space. A point past the grid gets the closest cell. */
	int32 GetCellIndex(FVector2f InPoint) const
	{
		const int32 CellX = FMath::Clamp(FMath::FloorToInt((InPoint.X - Origin.X) / CellSize), 0, Width - 1);
		const int32 CellY = FMath::Clamp(FMath::FloorToInt((InPoint.Y - Origin.Y) / CellSize), 0, Height - 1);
		return CellY * Width + CellX;
	}

	/** Returns whether the cell at the given index is erased all over */
	bool IsCellErased(int32 InCellIndex) const
	{
		return (CellStarts[InCellIndex] & ErasedCell) != 0;
	}

	/** Gets the entries of the cell at the given index */
	TConstArrayView<int32> GetCellEntries(int32 InCellIndex) const
	{
		const int32 First = static_cast<int32>(CellStarts[InCellIndex] & ~ErasedCell);
		const int32 End = static_cast<int32>(CellStarts[InCellIndex + 1] & ~ErasedCell);
		return TConstArrayView<int32>(Entries).Slice(First, End - First);
	}
};

/** Geometry of one primitive, in its own space */
struct FGeometryPrimitiveMesh
{
	struct FTriangle
	{
		int32 A;
		int32 B;
		int32 C;
	};

	/** All the vertices of the primitive */
	TArray<FVector2f> Vertices;

	/** Index into Vertices of the first EVertexGroup::Fill vertex. The vertices before it are EVertexGroup::Stroke. It is Vertices.Num() for a primitive without fill. */
	int32 FillVertexStart = 0;

	/** All the triangles of the primitive, indexing into Vertices */
	TArray<FTriangle> Triangles;

	/** Points of the primitive's strokes with opacities */
	TArray<FGeometryStrokePoint> StrokePoints;

	/** Range of StrokePoints that each vertex takes, or its list in StrokePointRangeLists. It is empty for a primitive without stroke opacities. */
	TArray<FGeometryStrokePointRange> VertexStrokePointRanges;

	/** Lists of ranges for the vertices that far parts of their stroke can reach, such as where the stroke loops back */
	TArray<FGeometryStrokePointRangeList> StrokePointRangeLists;

	/** Ranges of StrokePoints that the lists hold. A list goes from its most opaque range to its least. */
	TArray<FGeometryStrokePointRange> ListedStrokePointRanges;

	/** Highest opacity of the stroke points of each listed range */
	TArray<float> ListedStrokePointRangeOpacities;

	/** Bounding box of the vertices */
	FBox2f Bounds = FBox2f(ForceInit);
};

/**
 * Geometry of primitives next to each other in draw order, laid out one primitive after another.
 * It never changes once built.
 */
struct FGeometrySceneChunk
{
	/** Number of primitives in the chunk */
	int32 Num() const
	{
		return PrimitiveIds.Num();
	}

	/** Gets the vertices of the primitive at the given index in the chunk */
	TConstArrayView<FVector2f> GetPrimitiveVertices(int32 InIndex) const
	{
		return GetSlicedViewSafe(TConstArrayView<FVector2f>(Vertices), PrimitiveVertexStarts, InIndex);
	}

	/** Gets the triangles of the primitive at the given index in the chunk. They index into the vertices of the chunk. */
	TConstArrayView<FGeometryPrimitiveMesh::FTriangle> GetPrimitiveTriangles(int32 InIndex) const
	{
		return GetSlicedViewSafe(TConstArrayView<FGeometryPrimitiveMesh::FTriangle>(Triangles), PrimitiveTriangleStarts, InIndex);
	}

	/** Gets the stroke points of the primitive at the given index in the chunk */
	TConstArrayView<FGeometryStrokePoint> GetPrimitiveStrokePoints(int32 InIndex) const
	{
		return GetSlicedViewSafe(TConstArrayView<FGeometryStrokePoint>(StrokePoints), PrimitiveStrokePointStarts, InIndex);
	}

	/** Gets the stroke point range of each vertex of the primitive at the given index in the chunk. It is empty for a chunk without stroke opacities. */
	TConstArrayView<FGeometryStrokePointRange> GetPrimitiveVertexStrokePointRanges(int32 InIndex) const
	{
		if (VertexStrokePointRanges.IsEmpty())
		{
			return {};
		}
		return GetSlicedViewSafe(TConstArrayView<FGeometryStrokePointRange>(VertexStrokePointRanges), PrimitiveVertexStarts, InIndex);
	}

	/** Id of each primitive */
	TArray<FGuid> PrimitiveIds;

	/** Hash of each primitive's geometry */
	TArray<uint32> PrimitiveGeometryHashes;

	/** Colors of the vertex groups of each primitive */
	TArray<FVertexColors> PrimitiveColors;

	/** Bounding box of each primitive's vertices, in its own space */
	TArray<FBox2f> PrimitiveBounds;

	/** Index into Vertices of each primitive's first vertex. A primitive's vertices end where the next primitive's vertices start. */
	TArray<int32> PrimitiveVertexStarts;

	/** Index into Vertices of each primitive's first EVertexGroup::Fill vertex. The primitive's vertices before it are EVertexGroup::Stroke. */
	TArray<int32> PrimitiveFillVertexStarts;

	/** Index into Triangles of each primitive's first triangle. A primitive's triangles end where the next primitive's triangles start. */
	TArray<int32> PrimitiveTriangleStarts;

	/** Vertices of all the primitives, each in its primitive's own space */
	TArray<FVector2f> Vertices;

	/** Triangles of all the primitives, indexing into Vertices */
	TArray<FGeometryPrimitiveMesh::FTriangle> Triangles;

	/** Index into StrokePoints of each primitive's first stroke point. Each primitive's points end where the next one's start. */
	TArray<int32> PrimitiveStrokePointStarts;

	/** Stroke points of all the primitives, each in its primitive's own space */
	TArray<FGeometryStrokePoint> StrokePoints;

	/** Range of StrokePoints that each vertex takes, or its list in StrokePointRangeLists. It is empty for a chunk without stroke opacities. */
	TArray<FGeometryStrokePointRange> VertexStrokePointRanges;

	/** Lists of ranges for the vertices that far parts of their stroke can reach, such as where the stroke loops back */
	TArray<FGeometryStrokePointRangeList> StrokePointRangeLists;

	/** Ranges of StrokePoints that the lists hold. A list goes from its most opaque range to its least. */
	TArray<FGeometryStrokePointRange> ListedStrokePointRanges;

	/** Highest opacity of the stroke points of each listed range */
	TArray<float> ListedStrokePointRangeOpacities;
};

/** Geometry of every primitive of a scene, in draw order, split in chunks */
struct FGeometryScene
{
	/** Finds the chunk holding the primitive at the given index in the scene, or INDEX_NONE for an index past the primitives */
	int32 FindChunk(int32 InPrimitiveIndex) const
	{
		if (InPrimitiveIndex < 0 || InPrimitiveIndex >= PrimitiveCount)
		{
			return INDEX_NONE;
		}
		return Algo::UpperBound(ChunkPrimitiveStarts, InPrimitiveIndex) - 1;
	}

	/** Chunks holding the geometry of the primitives, in draw order */
	TArray<TSharedRef<const FGeometrySceneChunk>> Chunks;

	/** Index in the scene of each chunk's first primitive */
	TArray<int32> ChunkPrimitiveStarts;

	/** Number of primitives of all the chunks together */
	int32 PrimitiveCount = 0;

	/** Number of vertices of all the chunks together */
	int32 VertexCount = 0;

	/** Number of triangles of all the chunks together */
	int32 TriangleCount = 0;
};

/** Erase data of every primitive in a geometry scene. Drawing and hit tests use it to know which parts of each primitive are erased. */
struct FGeometrySceneErase
{
	/** Erase data of each primitive, parallel to the primitives of the geometry scene. Null for a primitive that no eraser reaches. */
	TArray<TSharedPtr<const FGeometryPrimitiveErase>> Primitives;

	/** Erase state of each primitive's geometry. A primitive with shown geometry close to an eraser can be Any even if none of it is erased. */
	TArray<EGeometryEraseState> PrimitiveEraseStates;
};

/** Places the primitives of a geometry scene. Updated on its own when only the scene transforms of the primitives change. */
struct FGeometryScenePlacement
{
	/** Transform of each primitive's geometry into the space of the scene */
	TArray<FTransform2f> PrimitiveTransforms;

	/** Bounding box of each primitive once placed */
	TArray<FBox2f> PrimitiveBoundingBoxes;
};

/** Number of a primitive's placements in one eraser container, and the eraser id of the last of them */
struct FGeometryEraserCount
{
	/** Number of the primitive's placements, or INDEX_NONE if the number is unknown */
	int32 Num = 0;

	/** Eraser id of the last placement, or an invalid id when there are none */
	FGuid LastId;

	bool operator==(const FGeometryEraserCount& InOther) const = default;
};

/** Counts of a primitive's placements, one for each eraser container */
struct FGeometryEraserCounts
{
	FGeometryEraserCount Lines;
	FGeometryEraserCount FreeLines;
	FGeometryEraserCount Lassos;
	FGeometryEraserCount Ellipses;
	FGeometryEraserCount Rectangles;
	FGeometryEraserCount Triangles;

	bool operator==(const FGeometryEraserCounts& InOther) const = default;
};

/** Caches the geometry of a single primitive */
struct FGeometryPrimitiveCache
{
	FGeometryPrimitiveCache(uint32 InGeometryHash, FGeometryPrimitiveMesh&& InMesh)
		: GeometryHash(InGeometryHash)
		, Mesh(MoveTemp(InMesh))
	{
	}

	/** Hash of the geometry this cache was built with */
	uint32 GeometryHash = 0;

	/** Geometry built with that hash */
	FGeometryPrimitiveMesh Mesh;

	/** Counts of the placements the erase data below was built with. They are the primitive's first placements in each eraser container. */
	FGeometryEraserCounts EraseEraserCounts;

	/** Erase state of the primitive's geometry */
	EGeometryEraseState EraseState = EGeometryEraseState::Shown;

	/** Erase state of the geometry in each cell of the erase data, row by row */
	TArray<EGeometryEraseState> CellEraseStates;

	/** Erase data built from those erasers, or null when no eraser reaches the primitive */
	TSharedPtr<const FGeometryPrimitiveErase> Erase;
};

/** Holds a cache of the primitives that have been built to re-use the generated geometry of primitives whose geometry properties have not changed. */
struct FGeometryCache
{
	/** Ids of the cached primitives, in the draw order of the rebuild that filled this cache */
	TArray<FGuid> Ids;
	/** Cached geometry of each primitive in Ids, parallel to it */
	TArray<FGeometryPrimitiveCache> Entries;
	/** Options the entries were built with. A change to options invalidates the entire cache. */
	FGeometryOptions Options;

	/** Chunks of the geometry scene the last rebuild made */
	TArray<TSharedRef<const FGeometrySceneChunk>> Chunks;

	/** True if some entries may hold erase data. New entries never do. */
	bool bHasEraseData = false;
};

/** Gets the total number of vertices and triangles all the scene geometry will need */
UE_API FGeometrySize GetSceneGeometrySize(const FDoodleScene& InScene, const FGeometryOptions& InOptions);

/** Gathers all the primitive geometry in draw order */
UE_API void GatherGeometryScenePrimitives(FGeometryPrimitives& OutPrimitives, const FDoodleScene& InScene);

/** Rebuilds the whole geometry scene, building every primitive from scratch */
UE_API void BuildGeometryScene(FGeometryScene& OutGeometryScene, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene, const FGeometryOptions& InOptions);

/**
 * Rebuilds the geometry scene, reusing the cached geometry of every primitive whose geometry data is unchanged.
 * The cache has to come from a previous rebuild of the scene, and is updated to match the geometry scene result.
 */
UE_API void BuildGeometryScene(FGeometryScene& OutGeometryScene, FGeometryCache& InOutCache, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene, const FGeometryOptions& InOptions);

/**
 * Builds the erase data of the primitives.
 * The cache has to come from the last geometry rebuild of the given primitives, and is updated to match the result.
 */
UE_API void BuildGeometrySceneErase(FGeometrySceneErase& OutErase, FGeometryCache& InOutCache, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene);

/** Makes the next build of the erase data build every primitive's erase data from scratch */
UE_API void ResetGeometryCacheErase(FGeometryCache& InOutCache);

/** Area that shape erasers erase, in the space of the shapes that define them */
struct FEraseArea
{
	/** Corners of the triangles that fill the shapes, three in a row for each triangle */
	TArray<FVector2f> TriangleCorners;

	/** Boxes of the rectangles. Each fades in from its edges. */
	TArray<FBox2f> Boxes;

	/** Path that the eraser's brush runs along for each shape except the rectangles. The path of a closed shape ends at its first point. */
	TArray<TArray<FVector2f>> BrushPaths;
};

/**
 * Builds the area that the lines, ellipses, rectangles, triangles and lassos of the scene erase. Every shape except a line counts as filled.
 * The area is in view box space. Its ellipse outlines have the points they get when drawn with the given view transform.
 */
UE_API void BuildEraseArea(FEraseArea& OutArea, const FDoodleScene& InShapes, const FViewTransform& InViewTransform);

/** Returns whether the given point of the primitive at the given index is erased fully. The point is in the primitive's own space. */
UE_API bool IsErased(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex, FVector2f InPoint);

/**
 * Gets how much of the primitive at the given index is left at the given point, from 0 to 1. The point is in the primitive's own space.
 * Agrees with the drawing, except that the drawing smooths edges thinner than a pixel.
 */
UE_API float GetEraseVisibility(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex, FVector2f InPoint);

/** Places the primitives of the geometry scene through the scene transforms of the scene the geometry was built from. */
UE_API void PlaceGeometryScenePrimitives(FGeometryScenePlacement& OutPlacement, const FGeometryScene& InGeometryScene, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene);

/**
 * Invokes the given functor for the ids of the primitives overlapping the given box. The options pick which geometry counts. Erased parts match what is drawn.
 * The primitives are iterated in reverse draw order.
 * If the functor returns false, the operation is stopped (early return).
 * The box should be in the space the placement places the primitives in.
 */
UE_API void ForEachOverlappingPrimitive(const FGeometryScene& InGeometryScene, const FGeometrySceneErase& InErase, const FGeometryScenePlacement& InPlacement, const FGeometryPrimitives& InPrimitives, const FBox2f& InBox, TFunctionRef<bool(const FGuid&)> InFunc, const FGeometryOverlapOptions& InOptions = FGeometryOverlapOptions());

} // UE::Doodle

#undef UE_API
