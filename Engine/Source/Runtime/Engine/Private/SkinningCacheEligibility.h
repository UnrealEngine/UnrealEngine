// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"
#include "SkinningSceneExtensionInterface.h"

class FSkeletalMeshRenderData;
enum class EBoneTransformStorageMode : uint8;
enum class ESkinCacheUsage : uint8;
enum class ESkinningCacheEligibility : uint8;
enum class ESkinningCacheMode : uint8;
struct FInstancedSkinnedMeshSceneProxyDesc;
struct FSkinnedMeshSceneProxyDesc;

namespace UE::SkinningCache
{
	/** Whether the render data fits the skinning cache's LOD, pose, and dispatch limits. */
	bool CanServeRenderData(const FSkeletalMeshRenderData& RenderData);

	/** Whether the instanced skinning cache can serve this render data and transform layout. */
	bool CanServeInstancedRenderData(const FSkeletalMeshRenderData& RenderData, EBoneTransformStorageMode StorageMode);

	/** r.Skinning.Cache.RayTracing. */
	bool IsRayTracingCacheEnabled();

	/** Morph targets and cloth come from the skinning scene extension (r.GPUSkin.BoneTransformAllocationMode 1) and the device's typed buffer views hold them. */
	bool IsDeformationInputsActive();

	/** Instanced skinned meshes with this usage can draw from the skinning cache on the platform (r.SkinCache.DefaultBehavior for 'Auto' in Allowed mode). */
	bool IsInstancedSkinnedMeshSupported(ESkinCacheUsage Usage, EShaderPlatform ShaderPlatform);

	/** A single skeletal mesh LOD draws from the skinning cache: the component's usage, else the asset LOD's usage, else the default. */
	bool IsRasterCacheLOD(ESkinCacheUsage ComponentUsage, ESkinCacheUsage AssetUsage, bool bIsIncludedByDefault);

	/** Raster cache mode after applying render-data support, transform layout, platform requirements, and mesh usage. */
	ESkinningCacheMode GetInstancedSkinnedMeshMode(
		const FInstancedSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		EBoneTransformStorageMode StorageMode,
		ERHIFeatureLevel::Type FeatureLevel);

	/** Ray-tracing eligibility for the mesh's render data, transform layout, render mode, and cache settings. */
	ESkinningCacheEligibility GetInstancedRayTracingEligibility(
		const FInstancedSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		EBoneTransformStorageMode StorageMode);

	/**
	 * What the skinning cache serves for a single skeletal mesh: no mesh deformer on any LOD,
	 * morph targets and cloth only when IsDeformationInputsActive, raster for the LODs in OutRasterLODMask
	 * (every LOD without inline skinning shaders, else by usage and r.SkinCache.DefaultBehavior), ray tracing for every LOD.
	 * Sections that recompute tangents keep their skinned tangents on platforms where the cache cannot recompute them.
	 */
	ESkinningCacheEligibility GetSkeletalMeshEligibility(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel,
		uint16& OutRasterLODMask);

	/**
	 * Morph targets and cloth of a single skeletal mesh come from the skinning scene extension:
	 * for every mesh the skinning cache serves (any Eligibility),
	 * and for meshes running a mesh deformer when the GPU skin cache ray traces none of their other LODs.
	 */
	bool HasSceneDeformationInputs(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel,
		ESkinningCacheEligibility Eligibility);

	/** What the skinning cache serves for a single Nanite skeletal mesh: ray tracing only, bones only (morph targets and cloth are ignored, as in Nanite raster). */
	ESkinningCacheEligibility GetNaniteSkeletalMeshEligibility(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel);

}
