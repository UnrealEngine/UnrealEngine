// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkinningCacheEligibility.h"

#include "ComponentRecreateRenderStateContext.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/SkinnedAsset.h"
#include "GPUSkinCache.h"
#include "HAL/IConsoleManager.h"
#include "InstanceLODOverrideDefinitions.h"
#include "InstancedSkinnedMeshSceneProxyDesc.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderUtils.h"
#include "RHIGlobals.h"
#include "SkeletalRenderGPUSkin.h"
#include "SkeletalRenderPublic.h"
#include "Engine/SkinnedAssetCommon.h"
#include "SkinnedMeshSceneProxyDesc.h"
#include "SkinningCacheDefinitions.h"
#include "SkinningSceneExtensionProxy.h"

static void RecreateRenderStates(IConsoleVariable*)
{
	FGlobalComponentRecreateRenderStateContext Context;
}

static int32 GSkinningCacheSkeletalMeshes = 0;
static FAutoConsoleVariableRef CVarSkinningCacheSkeletalMeshes(
	TEXT("r.Skinning.Cache.SkeletalMeshes"),
	GSkinningCacheSkeletalMeshes,
	TEXT("Skeletal meshes skin into the skinning cache when it can serve them (bones only, unified bone map, bones in the skinning scene extension); ")
	TEXT("other meshes keep the GPU skin cache or inline skinning."),
	FConsoleVariableDelegate::CreateStatic(&RecreateRenderStates),
	ECVF_RenderThreadSafe
);

static int32 GSkinningCacheDeformationInputs = 0;
static FAutoConsoleVariableRef CVarSkinningCacheDeformationInputs(
	TEXT("r.Skinning.Cache.DeformationInputs"),
	GSkinningCacheDeformationInputs,
	TEXT("Skeletal meshes with morph targets or cloth skin into the skinning cache, with morph deltas and cloth poses produced by the skinning scene extension ")
	TEXT("instead of the mesh object. 0: such meshes keep the GPU skin cache or inline skinning with the mesh object's morph targets and cloth."),
	FConsoleVariableDelegate::CreateStatic(&RecreateRenderStates),
	ECVF_RenderThreadSafe
);

static int32 GSkinningRasterCacheDefaultBehavior = 0;
static FAutoConsoleVariableRef CVarSkinningRasterCacheDefaultBehavior(
	TEXT("r.Skinning.Cache.Raster.DefaultBehavior"),
	GSkinningRasterCacheDefaultBehavior,
	TEXT("What instanced skinned mesh components with Skin Cache Usage 'Auto' do when inline skinning shaders are compiled.\n")
	TEXT(" 0: Exclusive, they skin inline (default)\n")
	TEXT(" 1: Inclusive, they use the skinning cache"),
	FConsoleVariableDelegate::CreateStatic(&RecreateRenderStates),
	ECVF_Default
);

static int32 GSkinningInstanceLOD = 1;
static FAutoConsoleVariableRef CVarSkinningInstanceLOD(
	TEXT("r.Skinning.InstanceLOD"),
	GSkinningInstanceLOD,
	TEXT("Instanced skinned mesh instances drawn from or traced through the skinning cache each select a LOD from their screen size (with the\n")
	TEXT("skeletal mesh LOD settings), and instance culling draws each instance only at that LOD."),
	FConsoleVariableDelegate::CreateStatic(&RecreateRenderStates),
	ECVF_RenderThreadSafe
);

static int32 GSkinningRasterCache = 1;
static FAutoConsoleVariableRef CVarSkinningRasterCache(
	TEXT("r.Skinning.Cache.Raster"),
	GSkinningRasterCache,
	TEXT("Instanced skinned meshes that opt in (Skin Cache Usage, r.Skinning.Cache.Raster.DefaultBehavior) draw from skinned vertices cached per animation slot and LOD instead of skinning in the vertex shader. ")
	TEXT("Meshes without inline skinning shaders always use the cache."),
	ECVF_RenderThreadSafe
);

#if RHI_RAYTRACING
static int32 GSkinningCacheRayTracing = 1;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracing(
	TEXT("r.Skinning.Cache.RayTracing"),
	GSkinningCacheRayTracing,
	TEXT("Ray trace skinned meshes with animated geometry from the skinning cache (sharing the dynamic geometry budget) instead of the static reference pose."),
	FConsoleVariableDelegate::CreateStatic(&RecreateRenderStates),
	ECVF_RenderThreadSafe
);
#endif

#if !UE_BUILD_SHIPPING
static int32 GSkinningRasterCacheDebugRequire = 0;
static FAutoConsoleVariableRef CVarSkinningRasterCacheDebugRequire(
	TEXT("r.Skinning.Cache.Raster.DebugRequire"),
	GSkinningRasterCacheDebugRequire,
	TEXT("Treats every instanced skinned mesh as if inline skinning shaders were not compiled (mandatory cache, reference pose over budget)."),
	FConsoleVariableDelegate::CreateStatic(&RecreateRenderStates),
	ECVF_Default
);
#endif

bool UE::SkinningCache::IsSupported(EShaderPlatform Platform)
{
	// @todo: Replace the Nintendo check with a platform capability for the 16 storage buffer (SSBO) slot limit.
	// The instance LOD override bindings push some BuildInstanceDrawCommands permutations past that limit.
	return IsGPUSkinCacheAvailable(Platform)
		&& IsGPUSkinPassThroughSupported(Platform)
		&& IsFeatureLevelSupported(Platform, ERHIFeatureLevel::SM5)
		&& !FDataDrivenShaderPlatformInfo::GetIsLanguageNintendo(Platform);
}

bool UE::SkinningCache::IsRequired(EShaderPlatform Platform)
{
	return !AreInlineSkinningShadersEnabled(Platform) && IsSupported(Platform);
}

namespace UE::SkinningCache
{
	bool CanServeRenderData(const FSkeletalMeshRenderData& RenderData)
	{
		if (!IsGPUSkinSceneExtensionEnabled() || !RenderData.HasUnifiedBoneMap() || uint32(RenderData.LODRenderData.Num()) > INSTANCE_LOD_OVERRIDE_MAX_LODS)
		{
			return false;
		}

		const uint64 MaxDispatchVertices = uint64(GRHIMaxDispatchThreadGroupsPerDimension.X) * SKINNING_CACHE_THREAD_GROUP_SIZE;
		for (const FSkeletalMeshLODRenderData& LODData : RenderData.LODRenderData)
		{
			const uint64 NumVertices = uint64(LODData.GetNumVertices());
			const bool bHasHighPrecisionTangents = LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis();
			const uint64 NumVertexBytes = SKINNING_CACHE_NUM_POSITION_BYTES + UE::HLSL::GetSkinningCacheNumTangentBytes(bHasHighPrecisionTangents);
			const uint64 NumPoseBytes = Align(NumVertices, uint64(SKINNING_CACHE_POSE_VERTEX_ALIGNMENT)) * NumVertexBytes;

			if (NumPoseBytes > SKINNING_CACHE_MAX_NUM_POSE_BYTES || NumVertices > MaxDispatchVertices)
			{
				return false;
			}
		}

		return true;
	}

	bool IsInstanceLODActive()
	{
		return GSkinningInstanceLOD != 0;
	}

	bool IsRasterCacheActive()
	{
		return GSkinningRasterCache != 0 && IsInstanceLODActive();
	}

	bool IsRayTracingCacheEnabled()
	{
#if RHI_RAYTRACING
		return GSkinningCacheRayTracing != 0;
#else
		return false;
#endif
	}

	bool IsDeformationInputsEnabled()
	{
		return GSkinningCacheDeformationInputs != 0;
	}

	bool IsInstancedSkinnedMeshSupported(ESkinCacheUsage Usage, EShaderPlatform ShaderPlatform)
	{
		const bool bUsesCache = (Usage == ESkinCacheUsage::Enabled) || (Usage != ESkinCacheUsage::Disabled && GSkinningRasterCacheDefaultBehavior != 0);
		return IsRequired(ShaderPlatform) || (IsSupported(ShaderPlatform) && bUsesCache);
	}

	ESkinningCacheMode GetInstancedSkinnedMeshMode(
		const FInstancedSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		bool bUsesSkeletonBatching,
		ERHIFeatureLevel::Type FeatureLevel)
	{
		const EShaderPlatform ShaderPlatform = GetFeatureLevelShaderPlatform(FeatureLevel);
		const bool bCacheCanServe = CanServeRenderData(RenderData) && !bUsesSkeletonBatching;

		if (bCacheCanServe)
		{
#if !UE_BUILD_SHIPPING
			const bool bDebugRequired = (GSkinningRasterCacheDebugRequire != 0) && IsSupported(ShaderPlatform);
#else
			const bool bDebugRequired = false;
#endif
			if (bDebugRequired || IsRequired(ShaderPlatform))
			{
				return ESkinningCacheMode::Required;
			}

			if (IsInstancedSkinnedMeshSupported(MeshDesc.InstancedSkinCacheUsage, ShaderPlatform))
			{
				return ESkinningCacheMode::Allowed;
			}

			return ESkinningCacheMode::Disabled;
		}

		if (IsRequired(ShaderPlatform))
		{
			const FString AssetPath = MeshDesc.SkinnedAsset ? MeshDesc.SkinnedAsset->GetPathName() : FString();
			UE_LOGF(LogSkeletalMesh, Warning, "%ls: the instanced skinning cache cannot serve it (too many LODs or vertices, no unified bone map, or skeleton batching), and this platform has no inline skinning shaders for instanced skinned meshes.",
				*AssetPath);
		}

		return ESkinningCacheMode::Disabled;
	}

	static bool CanServeSkeletalMesh(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel,
		bool bHasDeformationInputs)
	{
		const bool bServesRenderData = (GSkinningCacheSkeletalMeshes != 0)
			&& !MeshDesc.bRenderStatic
			&& GetBoneTransformAllocationMode() == EBoneTransformAllocationMode::Scene
			&& IsSupported(GetFeatureLevelShaderPlatform(FeatureLevel))
			&& CanServeRenderData(RenderData);

		if (!bServesRenderData)
		{
			return false;
		}

		const bool bServesDeformationInputs = bHasDeformationInputs
			&& IsDeformationInputsEnabled()
			&& UseGPUMorphTargets(FeatureLevel);

		for (int32 LODIndex = 0; LODIndex < RenderData.LODRenderData.Num(); ++LODIndex)
		{
			const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
			const bool bRecomputesTangents = LODData.RenderSections.ContainsByPredicate([](const FSkelMeshRenderSection& Section)
			{
				return Section.bRecomputeTangent;
			});

			const bool bHasDeformation = LODData.HasClothData() || LODData.MorphTargetVertexInfoBuffers.GetNumMorphs() > 0;
			const bool bIsServed = !MeshDesc.GetMeshDeformerInstanceForLOD(LODIndex)
				&& !bRecomputesTangents
				&& (!bHasDeformation || bServesDeformationInputs);

			if (!bIsServed)
			{
				return false;
			}
		}

		return true;
	}

	static bool CanRayTraceSkeletalMesh(const FSkeletalMeshRenderData& RenderData)
	{
#if RHI_RAYTRACING
		return RenderData.bSupportRayTracing && IsRayTracingAllowed() && IsRayTracingCacheEnabled();
#else
		return false;
#endif
	}

	ESkinningCacheEligibility GetSkeletalMeshEligibility(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel,
		uint16& OutRasterLODMask)
	{
		static_assert(INSTANCE_LOD_OVERRIDE_MAX_LODS <= 16, "The raster LOD mask holds one bit per LOD.");

		OutRasterLODMask = 0;

		const bool bHasDeformationInputs = true;
		if (!CanServeSkeletalMesh(MeshDesc, RenderData, FeatureLevel, bHasDeformationInputs))
		{
			return ESkinningCacheEligibility::None;
		}

		for (int32 LODIndex = 0; LODIndex < RenderData.LODRenderData.Num(); ++LODIndex)
		{
			if (MeshDesc.IsSkinCacheAllowed(LODIndex))
			{
				OutRasterLODMask |= uint16(1u << LODIndex);
			}
		}

		const ESkinningCacheEligibility Raster = (OutRasterLODMask != 0) ? ESkinningCacheEligibility::Raster : ESkinningCacheEligibility::None;
		const ESkinningCacheEligibility RayTracing = CanRayTraceSkeletalMesh(RenderData) ? ESkinningCacheEligibility::RayTracing : ESkinningCacheEligibility::None;
		return Raster | RayTracing;
	}

	ESkinningCacheEligibility GetNaniteSkeletalMeshEligibility(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel)
	{
		const bool bHasDeformationInputs = false;
		const bool bIsRayTraced = CanServeSkeletalMesh(MeshDesc, RenderData, FeatureLevel, bHasDeformationInputs) && CanRayTraceSkeletalMesh(RenderData);
		return bIsRayTraced ? ESkinningCacheEligibility::RayTracing : ESkinningCacheEligibility::None;
	}

	bool CanRayTraceInstancedSkinnedMesh(const FSkeletalMeshRenderData& RenderData, bool bRenderStatic)
	{
		return !bRenderStatic && CanServeRenderData(RenderData) && IsRayTracingCacheActive();
	}
}
