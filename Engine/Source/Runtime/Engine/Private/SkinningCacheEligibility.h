// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"
#include "SkinningSceneExtensionInterface.h"

class FSkeletalMeshRenderData;
enum class ESkinCacheUsage : uint8;
enum class ESkinningCacheEligibility : uint8;
enum class ESkinningCacheMode : uint8;
struct FInstancedSkinnedMeshSceneProxyDesc;
struct FSkinnedMeshSceneProxyDesc;

namespace UE::SkinningCache
{
	/**
	 * The skinning cache can hold every LOD of the render data: bones come from the skinning scene extension, the bone map is unified,
	 * the LOD count fits the instance state words, and every LOD fits one pose and one skin dispatch.
	 */
	bool CanServeRenderData(const FSkeletalMeshRenderData& RenderData);

	/** r.Skinning.Cache.RayTracing. */
	bool IsRayTracingCacheEnabled();

	/** Instanced skinned meshes with this usage can draw from the skinning cache on the platform (r.Skinning.Cache.Raster.DefaultBehavior for 'Auto'). */
	bool IsInstancedSkinnedMeshSupported(ESkinCacheUsage Usage, EShaderPlatform ShaderPlatform);

	/**
	 * How the skinning cache serves an instanced skinned mesh: required without inline skinning shaders (or with
	 * r.Skinning.Cache.Raster.DebugRequire), allowed by the component's usage, else disabled.
	 */
	ESkinningCacheMode GetInstancedSkinnedMeshMode(
		const FInstancedSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		bool bUsesSkeletonBatching,
		ERHIFeatureLevel::Type FeatureLevel);

	/**
	 * What the skinning cache serves for a single skeletal mesh. Raster (r.Skinning.Cache.SkeletalMeshes): bones only on every LOD (no
	 * morph targets, clothing, recompute tangents, high precision tangents, mesh deformer or skin weight profiles), bones allocated in
	 * the scene, and a platform whose vertex shaders read the cache. RayTracing (r.Skinning.Cache.RayTracing) on top of raster.
	 */
	ESkinningCacheEligibility GetSkeletalMeshEligibility(const FSkinnedMeshSceneProxyDesc& MeshDesc, const FSkeletalMeshRenderData& RenderData, ERHIFeatureLevel::Type FeatureLevel);
}
