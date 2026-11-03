// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DoodleGeo.h"
#include "DoodleGeoOverlap.h"
#include "DoodleScene.h"
#include "Containers/ArrayView.h"
#include "Containers/StaticArray.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/MathFwd.h"
#include "Math/TransformCalculus2D.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "Primitives/DoodleEraser.h"
#include "Primitives/DoodleSceneTransform.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FDoodleScene;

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
	 * Reads the scene transform the geometry the matching FBuildGeometry produces is placed through.
	 * FBuildGeometry and FHashGeometry must not read it, so that moving a primitive re-uses its geometry instead of rebuilding it.
	 */
	using FGetSceneTransform = FPrimitiveSceneTransform(*)(const FDoodleScene& InScene, int32 InPrimitiveIndex);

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

	/** Gets the function that reads the scene transform of the primitive at the given index */
	FGetSceneTransform GetSceneTransformFunction(int32 InPrimitiveIndex) const
	{
		return GetSceneTransformFunctions[static_cast<uint32>(Types[InPrimitiveIndex])];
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

	/** Pointers to functions to read the scene transform placing the built geometry */
	TFunctionTable<FGetSceneTransform> GetSceneTransformFunctions{};

	/** Pointers to functions to read the colors the built geometry's vertex roles resolve to */
	TFunctionTable<FGetVertexColors> GetVertexColorsFunctions{};
};

/** One point of an eraser's path, in its primitive's own space */
struct FGeometryErasePoint
{
	FVector2f Position = FVector2f::ZeroVector;

	/** Half the width of the eraser at the point */
	float Radius = 0.f;

	/** Index of the point's stroke in the strokes of the erase data */
	int32 Stroke = 0;
};

/** Erase data of one primitive. It holds the paths of its erasers, and a grid of cells over its geometry that lists the segments reaching each cell. */
struct FGeometryPrimitiveErase
{
	/** Marks a cell that is erased all over, by one segment or by several together. Such a cell lists no segments. */
	static constexpr uint32 ErasedCell = 1u << 31;

	/** Points of the paths of the primitive's erasers, near its geometry */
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

	/** Segments each cell lists, as the index in Points of their start. A segment ends at the next point. */
	TArray<int32> Entries;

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

	/** Gets the segments that reach the cell at the given index, as the index in Points of their start */
	TConstArrayView<int32> GetCellEntries(int32 InCellIndex) const
	{
		const int32 First = static_cast<int32>(CellStarts[InCellIndex] & ~ErasedCell);
		const int32 End = static_cast<int32>(CellStarts[InCellIndex + 1] & ~ErasedCell);
		return TConstArrayView<int32>(Entries).Slice(First, End - First);
	}
};

/** Geometry of every primitive of a scene. */
struct FGeometryScene
{
	/**
	 * Indices to the starting points of the triangles.
	 * The end range of the triangles is determined by the next element in this array.
	 * E.g. if the TriangleStarts are (0, 5, 9, 11) then the effective triangle ranges evaluate to:
	 * [0, 5), [5, 9), [9, 11), [11, Triangles.Num()).
	 * These indices map to the 'Triangles' array.
	 */
	TArray<int32> PrimitiveTriangleStarts;

	/** Indices to the starting vertices of each primitive, ranged in the same way as PrimitiveTriangleStarts but into 'Vertices' */
	TArray<int32> PrimitiveVertexStarts;

	/** Bounding boxes of each primitive */
	TArray<FBox2f> PrimitiveLocalBoundingBoxes;

	/** All the vertices in the scene, each in its primitive's own space */
	TArray<FVector2f> Vertices;

	/** All the vertex colors in the scene, parallel to Vertices. */
	TArray<FLinearColor> VertexColors;

	struct FTriangle
	{
		int32 A;
		int32 B;
		int32 C;
	};
	/** All the triangles in the scene */
	TArray<FTriangle> Triangles;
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

/** Caches the geometry of a single primitive */
struct FGeometryPrimitiveCache
{
	/** Hash of the geometry this cache was built with */
	uint32 GeometryHash = 0;

	/** All the vertices of a primitive */
	TArray<FVector2f> Vertices;

	/**
	 * Index into Vertices of the first EVertexGroup::Fill vertex, every vertex before should be EVertexGroup::Stroke.
	 * For built primitives with no fill, this will be set to Vertices.Num().
	 */
	int32 FillVertexStart = INDEX_NONE;

	/** All the triangles of a primitive */
	TArray<FGeometryScene::FTriangle> Triangles;

	/** Number of erasers the erase data below was built with. They are the primitive's first erasers. */
	int32 EraseEraserCount = 0;

	/** Id of the last of those erasers */
	FGuid EraseLastEraserId;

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
