// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"
#include "SkinningSceneExtensionInterface.h"

class FSkeletalMeshLODRenderData;
class FSkeletalMeshRenderData;
enum class EBoneTransformStorageMode : uint8;
enum class ESkinCacheUsage : uint8;
enum class ESkinningCacheEligibility : uint8;
enum class ESkinningCacheMode : uint8;
struct FInstancedSkinnedMeshSceneProxyDesc;
struct FSkinnedMeshSceneProxyDesc;

namespace UE::SkinningCache
{
	/** Whether the render data fits the skinning cache's LOD and pose limits, and dispatches of at most MaxDispatchThreadGroups groups. */
	bool CanServeRenderData(const FSkeletalMeshRenderData& RenderData, uint32 MaxDispatchThreadGroups);

	/** Whether the instanced skinning cache can serve this render data and transform layout. */
	bool CanServeInstancedRenderData(const FSkeletalMeshRenderData& RenderData, EBoneTransformStorageMode StorageMode, uint32 MaxDispatchThreadGroups);

	/** r.Skinning.Cache.RayTracing. */
	bool IsRayTracingCacheEnabled();

	/** The device's typed buffer views can hold the skinning scene extension's morph targets and cloth. */
	bool IsDeformationInputsSupported();

	/** Instanced skinned meshes with this usage can draw from the skinning cache on the platform (r.SkinCache.DefaultBehavior for 'Auto' in Allowed mode). */
	bool IsInstancedSkinnedMeshSupported(ESkinCacheUsage Usage, EShaderPlatform ShaderPlatform);

	/** A single skeletal mesh LOD draws from the skinning cache: the component's usage, else the asset LOD's usage, else the default. */
	bool IsRasterCacheLOD(ESkinCacheUsage ComponentUsage, ESkinCacheUsage AssetUsage, bool bIsIncludedByDefault);

	bool HasValidSections(const FSkeletalMeshLODRenderData& LODData);

	/** Raster cache mode after applying render-data support, transform layout, platform requirements, and mesh usage. */
	ESkinningCacheMode GetInstancedSkinnedMeshMode(
		const FInstancedSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		EBoneTransformStorageMode StorageMode,
		ERHIFeatureLevel::Type FeatureLevel);

	/** Ray-tracing eligibility for the mesh's render data, transform layout, render mode, and the cache settings of the feature level's platform. */
	ESkinningCacheEligibility GetInstancedRayTracingEligibility(
		const FInstancedSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		EBoneTransformStorageMode StorageMode,
		ERHIFeatureLevel::Type FeatureLevel);

	/**
	 * What the skinning cache serves for a single skeletal mesh: no mesh deformer on any LOD,
	 * morph targets and cloth only when IsDeformationInputsSupported, raster for the LODs in OutRasterLODMask (LODs with valid sections:
	 * all of them without inline skinning shaders, else by usage and r.SkinCache.DefaultBehavior), ray tracing for every LOD.
	 * Sections that recompute tangents keep their skinned tangents on platforms where the cache cannot recompute them.
	 */
	ESkinningCacheEligibility GetSkeletalMeshEligibility(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel,
		uint16& OutRasterLODMask);

	/** What the skinning cache serves for a single Nanite skeletal mesh: ray tracing only, bones only (morph targets and cloth are ignored, as in Nanite raster). */
	ESkinningCacheEligibility GetNaniteSkeletalMeshEligibility(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel);

}
