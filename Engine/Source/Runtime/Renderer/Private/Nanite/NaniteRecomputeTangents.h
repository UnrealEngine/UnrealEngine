// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderGraphFwd.h"
#include "ShaderParameterMacros.h"

class FScene;
class FViewInfo;
class FSceneUniformBuffer;
class FNaniteShadingUniformParameters;

namespace Nanite
{

struct FRasterResults;

/** Recompute tangents parameters of the raster bin count pass (NaniteRecomputeTangentsAllocate.ush). */
BEGIN_SHADER_PARAMETER_STRUCT(FRecomputeTangentsAllocateParameters, )
	SHADER_PARAMETER(uint32, RecomputeMaterialMode)
	SHADER_PARAMETER(uint32, RecomputeMaxClusters)
	SHADER_PARAMETER(uint32, RecomputeMaxVertices)
	SHADER_PARAMETER(uint32, RecomputeClusterHashMask)
	SHADER_PARAMETER(uint32, bRecomputeStats)
	SHADER_PARAMETER(float, RecomputeMinScreenSize)
	SHADER_PARAMETER(float, RecomputeFadeRcpRange)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWRecomputeState)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<FUintVector2>, RWRecomputeClusters)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, RWRecomputeClusterHash)
END_SHADER_PARAMETER_STRUCT()

/** Per frame cluster selection state, filled by the raster bin count pass and consumed by RecomputeSkinnedTangents. */
struct FRecomputeTangentsAllocation
{
	FRDGBufferRef	State			= nullptr;
	FRDGBufferRef	Clusters		= nullptr;
	FRDGBufferRef	ClusterHash		= nullptr;
	uint32			MaterialMode	= 0;
	uint32			MaxClusters		= 0;
	uint32			MaxVertices		= 0;
	uint32			ClusterHashSize	= 0;
	float			MinScreenSize	= 0.0f;
	float			FadeRcpRange	= 0.0f;
	bool			bStats			= false;

	bool IsValid() const { return State != nullptr; }
};

/**
 * Recompute tangents for Nanite skinned meshes.
 *
 * Cluster selection is folded into the primary view's raster bin count pass, which already visits every visible cluster: for every
 * visible cluster of a deforming Nanite skinned primitive that requests it (LOD0 sections with bRecomputeTangent, see
 * r.Nanite.Skinning.RecomputeTangents), a normal range is allocated and the cluster is recorded. The remaining passes run after the
 * visibility buffer is complete and before material shading: the cluster is skinned once, angle weighted face normals are accumulated per vertex, and normals of vertices whose triangle fan
 * crosses the cluster boundary (or a UV / hard edge seam) are welded through a per-frame hash keyed by quantized rest position.
 * Material shading then replaces the skinned vertex normal with the recomputed one and re-orthogonalizes the tangent.
 *
 * Only data for clusters in the rendered cut is produced; nothing is changed in the Nanite build data, raster, shadows or velocity.
 * On success, the output buffers are stored in RasterResults and consumed via SetRecomputedNormalsShadingParameters.
 */
/** Where in the frame RecomputeSkinnedTangents is issued (r.Nanite.Skinning.RecomputeTangents.Placement). Only base pass shading consumes the result. */
enum class ERecomputeTangentsPlacement : uint8
{
	AfterVisBuffer,		// Right after the Nanite visibility buffer
	AfterDepthExport,	// After the Nanite depth / velocity export
	BeforeBasePass,		// Just before the base pass (after Lumen scene update / lighting, decals, ...)
};

ERecomputeTangentsPlacement GetRecomputeTangentsPlacement();

/**
 * Called by the Nanite renderer for contexts with FConfiguration::bRecomputeSkinnedTangents. Returns an invalid allocation (no GPU work,
 * no transient memory, regular binning shader) when nothing in the scene can use the feature; otherwise creates and clears the per frame
 * selection state that the raster bin count pass fills.
 */
FRecomputeTangentsAllocation CreateRecomputeTangentsAllocation(FRDGBuilder& GraphBuilder, const FScene& Scene);

void SetRecomputeTangentsAllocateParameters(FRDGBuilder& GraphBuilder, const FRecomputeTangentsAllocation& Allocation, FRecomputeTangentsAllocateParameters& OutParameters);

void RecomputeSkinnedTangents(
	FRDGBuilder& GraphBuilder,
	const FScene& Scene,
	const FViewInfo& View,
	FSceneUniformBuffer& SceneUniformBuffer,
	FRasterResults& RasterResults);

/**
 * Fills the recomputed normals members of the Nanite shading uniform buffer. Pass null RasterResults (or results without
 * recomputed normals) for shading passes that do not use the primary view's visible cluster list; the lookup is then disabled.
 */
void SetRecomputedNormalsShadingParameters(
	FRDGBuilder& GraphBuilder,
	FNaniteShadingUniformParameters& UniformParameters,
	const FRasterResults* RasterResults);

/** Returns the recomputed normals buffers of RasterResults, or dummy buffers and a zero hash mask (lookup disabled) when unavailable. */
void GetRecomputedNormalsBuffers(
	FRDGBuilder& GraphBuilder,
	const FRasterResults* RasterResults,
	uint32& OutClusterHashMask,
	FRDGBufferSRVRef& OutClusterHash,
	FRDGBufferSRVRef& OutNormals,
	uint32& OutAllMaterials);

/** Submode of the 'RecomputedNormals' Nanite visualization (r.Nanite.Skinning.RecomputeTangents.Visualize). */
uint32 GetRecomputedNormalsVisualizeMode();

} // namespace Nanite
