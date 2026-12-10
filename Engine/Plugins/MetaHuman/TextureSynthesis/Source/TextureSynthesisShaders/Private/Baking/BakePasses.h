// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BakeMeshData.h"
#include "Baking/AOBakeGPU.h"
#include "Baking/CurvatureBakeGPU.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "RenderGraphFwd.h"

/**
 * The pass builders of the AO bake and the curvature bake, which the per-mesh lighting cache (HeadLightingCache.h) adds
 * to its render graphs.
 */
namespace UE::TextureSynthesis::Baking::Private
{
/** The mesh data of FBakeMeshData in a render graph. TreeOrder is only created when requested; the AO bake does not read it. */
struct FBakeMeshBuffers
{
	FRDGBufferRef Nodes = nullptr;
	FRDGBufferRef BVHTriangles = nullptr;
	FRDGBufferRef Surface = nullptr;
	FRDGBufferRef GridCells = nullptr;
	FRDGBufferRef GridTriangles = nullptr;
	FRDGBufferRef TreeOrder = nullptr;
	FIntPoint GridSize = FIntPoint::ZeroValue;
};

/** Uploads the mesh data without copies; Data must stay alive until the graph has executed. */
FBakeMeshBuffers CreateBakeMeshBuffers(FRDGBuilder& GraphBuilder, const FBakeMeshData& Data, bool bWithTreeOrder);

/**
 * Uploads the surface data and the UV grid of Data (PrepareBakeMeshSurface) without copies, and takes the tree buffers
 * of Tree, which hold the tree of the same mesh: the passes of another map size share the tree. Data must stay alive
 * until the graph has executed.
 */
FBakeMeshBuffers CreateBakeMeshSurfaceBuffers(FRDGBuilder& GraphBuilder, const FBakeMeshData& Data, const FBakeMeshBuffers& Tree);

/** The stock cosine ray set of the AO bake with its horizon-bias weights, as the stock CPU evaluator builds it. */
bool BuildAORays(const FAOBakeSettings& Settings, TArray<FVector4f>& OutRays, float& OutInverseTotalRayWeight, FString& OutError);

struct FAOBakeBuffers
{
	/** One float per texel: visibility. */
	FRDGBufferRef AO = nullptr;
	/** One float4 per texel: the unit normal in xyz. */
	FRDGBufferRef Normals = nullptr;
	/** One uint per texel: sample count in the low 16 bits, bit 16 for a gutter texel. */
	FRDGBufferRef TexelInfo = nullptr;
};

/** The row dispatches of the AO bake and its gutter pass. Rays holds the float4 ray set of BuildAORays. */
FAOBakeBuffers AddAOBakePasses(FRDGBuilder& GraphBuilder, const FBakeMeshBuffers& Mesh, FRDGBufferRef Rays, int32 NumRays, float InverseTotalRayWeight,
	const FAOBakeSettings& Settings);

/** The ring directions of the secondary rays: angle 2 pi (k + 0.5) / count. */
void BuildRingOffsets(int32 NumSecondaryRays, TArray<FVector2f>& OutOffsets);

struct FCurvatureBakeBuffers
{
	/** One float per texel: mean curvature in 1/mesh unit. */
	FRDGBufferRef Curvature = nullptr;
	/** One uint per texel: samples with a secondary hit in the low 16 bits, bit 16 for a gutter texel. */
	FRDGBufferRef TexelInfo = nullptr;
};

/** The row dispatches of the curvature bake and its gutter pass. Mesh needs TreeOrder; RingOffsets holds BuildRingOffsets. */
FCurvatureBakeBuffers AddCurvatureBakePasses(FRDGBuilder& GraphBuilder, const FBakeMeshBuffers& Mesh, FRDGBufferRef RingOffsets, const FCurvatureBakeSettings& Settings);

/**
 * Painter's stored curvature value of every texel on the CPU: PainterCurvatureValue for a texel with texel info, 0.5
 * otherwise. Also fills the raw range of InOutResult.
 */
void ToneMapCurvature(const FCurvatureBakeSettings& Settings, FCurvatureBakeResult& InOutResult);
}
