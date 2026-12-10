// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/AOBakeGPU.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"
#include "Math/Vector4.h"

/**
 * The GPU data of a mesh that is baked onto itself, shared by the AO bake (AOBakeGPU.cpp) and the curvature bake
 * (CurvatureBakeGPU.cpp): a binned surface-area-heuristic tree for the rays and a UV grid for the texel samples.
 * The shader side is Shaders/Private/BakeCommon.ush.
 */
struct FShaderCompilerEnvironment;

namespace UE::TextureSynthesis::Baking::Private
{
/** float4 entries per triangle of the surface data (SURFACE_STRIDE in BakeCommon.ush). */
constexpr uint32 SurfaceStride = 9;
constexpr int32 GridCellPixels = 4;
/** Texel info: the sample count in the low 16 bits (SAMPLE_COUNT_MASK) and the gutter flag (GUTTER_FLAG). */
constexpr uint32 SampleCountMask = 0xFFFF;
constexpr uint32 GutterFlag = 0x10000;
/** The deepest level of the tree. The shader traversal pushes at most one node per level onto its stack. */
constexpr int32 MaxTreeDepth = 30;
/** Entries of the shader traversal stack (STACK_SIZE in BakeCommon.ush). */
constexpr int32 TraversalStackSize = 32;
static_assert(MaxTreeDepth < TraversalStackSize, "The shader traversal stack must hold one entry per tree level.");

/** Sets the constants above as the defines of BakeCommon.ush, for the shaders that include it. */
void SetBakeCommonDefines(FShaderCompilerEnvironment& OutEnvironment);

struct FGridCell
{
	uint32 First = 0;
	uint32 Count = 0;
};

struct FBakeMeshData
{
	/** Two float4 per tree node: (min, first child or first triangle), (max, triangle count). */
	TArray<FVector4f> Nodes;
	/** Three float4 per triangle in tree order: v0, v1 - v0, v2 - v0, in centered positions. */
	TArray<FVector4f> BVHTriangles;
	/** Mesh triangle index of each tree slot. */
	TArray<uint32> TreeOrder;
	/** Nine float4 per triangle in mesh order: p0, p1, p2, n0, n1, n2, (uv0, uv1), (uv2, 0, 0), pixel-to-barycentric matrix. */
	TArray<FVector4f> Surface;
	TArray<FGridCell> GridCells;
	TArray<uint32> GridTriangles;
	FIntPoint GridSize = FIntPoint::ZeroValue;
	int32 Depth = 0;
};

/**
 * Centers the mesh on its bounding-box center, builds the tree, the surface data and the UV grid in pixel units of a
 * Width x Height image. Triangles enter every grid cell within GutterSize texel diagonals of their UV triangle.
 */
void PrepareBakeMesh(const FAOBakeMesh& Mesh, int32 Width, int32 Height, int32 GutterSize, FBakeMeshData& Out);

/**
 * The part of PrepareBakeMesh that does not depend on the image size: Nodes, BVHTriangles, TreeOrder and Depth. The
 * passes of every map size of one mesh can share it.
 */
void PrepareBakeMeshTree(const FAOBakeMesh& Mesh, FBakeMeshData& Out);

/** The part of PrepareBakeMesh that depends on the image size: Surface, GridCells, GridTriangles and GridSize. */
void PrepareBakeMeshSurface(const FAOBakeMesh& Mesh, int32 Width, int32 Height, int32 GutterSize, FBakeMeshData& Out);
}
