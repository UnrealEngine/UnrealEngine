// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Geometry/DoodleGeoScene.h"
#include "Math/MathFwd.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"

namespace UE::Doodle
{

struct FDoodleErasers;
struct FDoodleLassos;
struct FGeometryPrimitiveErase;

/** Fill of one shape eraser, and the path its brush runs along */
struct FEraseAreaMesh
{
	/** Vertices of the fill */
	TArray<FVector2f> Vertices;

	/** Triangles of the fill, as indices into Vertices */
	TArray<FGeometryPrimitiveMesh::FTriangle> Triangles;

	/** Path the eraser's brush runs along. For a shape with a fill, it is the closed outline, and its last point is its first point again. */
	TArray<FVector2f> BrushPath;
};

/** Returns whether the given points are the two ends of a line with a length */
bool HasLineLength(TConstArrayView<FVector2f> InPoints);

/** Returns whether a rectangle of the given size has an area */
bool HasRectangleArea(FVector2f InSize);

/** Returns whether an ellipse of the given radii has an area */
bool HasEllipseArea(FVector2f InRadius);

/** Returns whether the given points are the three corners of a triangle with an area */
bool HasTriangleArea(TConstArrayView<FVector2f> InPoints);

/** Gets the simplified points of the lasso at the given index, placed by its offset. The points are empty if they don't form a path. */
void GetLassoEraserPoints(TArray<FVector2f>& OutPoints, const FDoodleLassos& InLassos, int32 InIndex);

/** Placements on one primitive, as indices into the placements of each eraser container of FDoodleErasers, in the order they were made */
struct FPrimitiveEraserIndices
{
	TConstArrayView<int32> Lines;
	TConstArrayView<int32> FreeLines;
	TConstArrayView<int32> Lassos;
	TConstArrayView<int32> Ellipses;
	TConstArrayView<int32> Rectangles;
	TConstArrayView<int32> Triangles;

	/** Returns whether the primitive has no placements */
	bool IsEmpty() const
	{
		return Lines.IsEmpty() && FreeLines.IsEmpty() && Lassos.IsEmpty() && Ellipses.IsEmpty() && Rectangles.IsEmpty() && Triangles.IsEmpty();
	}
};

/** Meshes of the erasers of one eraser container, which the placements of each eraser share */
struct FSharedEraseAreaMeshes
{
	/** Mesh of each eraser that has one, in the space of the erasers */
	TArray<FEraseAreaMesh> Meshes;

	/** Index in Meshes of the mesh of each eraser, or INDEX_NONE if it has none */
	TArray<int32> MeshIndices;
};

/** Meshes of the lasso, ellipse and triangle erasers that the erase data of several primitives share */
struct FSharedEraserMeshes
{
	FSharedEraseAreaMeshes Lassos;
	FSharedEraseAreaMeshes Ellipses;
	FSharedEraseAreaMeshes Triangles;
};

/** Builds one mesh for each lasso, ellipse and triangle eraser that the given placements of several primitives use */
void BuildSharedEraserMeshes(FSharedEraserMeshes& OutMeshes, const FDoodleErasers& InErasers, TConstArrayView<FPrimitiveEraserIndices> InPrimitiveErasers);

/**
 * Builds the erase data of one primitive.
 * Returns null when no eraser reaches the primitive. Returns the earlier data when the new erasers change nothing.
 * @param InBounds Bounds of the primitive's geometry, in its own space
 * @param InErasers Erasers of the scene
 * @param InEraserIndices Indices of the primitive's placements
 * @param InSharedMeshes Meshes of the erasers. Any of them can be missing.
 * @param InEarlier Previous erase build data over the same bounds, or null if no previous erase build data exists.
 * @param InNewEraserIndices Indices of the primitive's placements that the earlier data doesn't have. It is not used without earlier data.
 */
TSharedPtr<const FGeometryPrimitiveErase> BuildPrimitiveErase(const FBox2f& InBounds, const FDoodleErasers& InErasers, const FPrimitiveEraserIndices& InEraserIndices, const FSharedEraserMeshes& InSharedMeshes, const TSharedPtr<const FGeometryPrimitiveErase>& InEarlier = nullptr, const FPrimitiveEraserIndices& InNewEraserIndices = {});

/** Returns whether the given point of a primitive is erased fully. The point is in the primitive's own space. Agrees with the drawing. */
bool IsPointErased(const FGeometryPrimitiveErase& InErase, FVector2f InPoint);

/** Gets how much of a primitive is still visible at the given point after soft and partial strokes, from 0 to 1. The point is in the primitive's own space. */
float GetPointVisibility(const FGeometryPrimitiveErase& InErase, FVector2f InPoint);

/** Returns whether all of the given convex polygon is erased fully. The polygon is in the primitive's own space, inside the cell at the given index. */
bool IsPolygonErased(const FGeometryPrimitiveErase& InErase, int32 InCellIndex, TConstArrayView<FVector2f> InPolygon);

} // UE::Doodle
