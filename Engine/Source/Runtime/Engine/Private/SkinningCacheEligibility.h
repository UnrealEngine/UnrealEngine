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

	/** r.Skinning.Cache.DeformationInputs. */
	bool IsDeformationInputsEnabled();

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
	 * What the skinning cache serves for a single skeletal mesh: no mesh deformer or recomputed tangents on any LOD,
	 * morph targets and cloth only with r.Skinning.Cache.DeformationInputs, raster for the LODs in OutRasterLODMask
	 * (the others draw inline), ray tracing for every LOD.
	 */
	ESkinningCacheEligibility GetSkeletalMeshEligibility(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel,
		uint16& OutRasterLODMask);

	/** What the skinning cache serves for a single Nanite skeletal mesh: ray tracing only, under the single mesh conditions without morph targets or cloth. */
	ESkinningCacheEligibility GetNaniteSkeletalMeshEligibility(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel);

	/** Instanced skinned meshes with this render data ray trace animated geometry from the skinning cache. */
	bool CanRayTraceInstancedSkinnedMesh(const FSkeletalMeshRenderData& RenderData, bool bRenderStatic);
}
