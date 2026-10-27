// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkinningCacheEligibility.h"

#include "ComponentRecreateRenderStateContext.h"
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

static int32 GSkinningCacheDefaultBehavior = 1;
static FAutoConsoleVariableRef CVarSkinningCacheDefaultBehavior(
	TEXT("r.Skinning.Cache.DefaultBehavior"),
	GSkinningCacheDefaultBehavior,
	TEXT("What skeletal mesh LODs and instanced skinned meshes with Skin Cache Usage 'Auto' do when the skinning cache serves them and inline skinning shaders are compiled.\n")
	TEXT(" 0: Exclusive, they draw with inline skinning\n")
	TEXT(" 1: Inclusive, they draw from the skinning cache (default)"),
	FConsoleVariableDelegate::CreateStatic(&RecreateRenderStates),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarSkinningCacheCompileShaders(
	TEXT("r.Skinning.Cache.CompileShaders"),
	0,
	TEXT("Select which skinning paths to compile shaders for.\n")
	TEXT(" 0: inline skinning only (default)\n")
	TEXT(" 1: inline skinning and the skinning cache\n")
	TEXT(" 2: the skinning cache only, on platforms that support it"),
	ECVF_RenderThreadSafe | ECVF_ReadOnly
);

static TAutoConsoleVariable<bool> CVarSkinningCacheAllow(
	TEXT("r.Skinning.Cache.Allow"),
	true,
	TEXT("Whether the skinning cache is allowed (ES3.1 and up, except OpenGL)."),
	ECVF_RenderThreadSafe | ECVF_ReadOnly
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

bool UE::SkinningCache::IsRequired(EShaderPlatform Platform)
{
	return !AreInlineSkinningShadersEnabled(Platform) && IsAvailable(Platform);
}

bool UE::SkinningCache::IsRequiredForInstancedSkinnedMeshes(EShaderPlatform Platform)
{
	return IsRequired(Platform) && RHISupportsManualVertexFetch(Platform);
}

namespace UE::SkinningCache
{
	bool CanServeRenderData(const FSkeletalMeshRenderData& RenderData)
	{
		if (!IsGPUSkinSceneExtensionEnabled() || uint32(RenderData.LODRenderData.Num()) > INSTANCE_LOD_OVERRIDE_MAX_LODS)
		{
			return false;
		}

		const uint64 MaxDispatchVertices = uint64(GRHIMaxDispatchThreadGroupsPerDimension.X) * SKINNING_CACHE_THREAD_GROUP_SIZE;
		const uint64 MaxTypedViewElements = GetMaxTypedViewElements();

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

			const FSkinWeightDataVertexBuffer* WeightData = LODData.SkinWeightVertexBuffer.GetDataVertexBuffer();
			const uint64 NumPositionElements = NumVertices * 3;
			const uint64 NumTangentElements = NumVertices * 2;
			const uint64 NumWeightElementBytes = (WeightData && WeightData->GetVariableBonesPerVertex()) ? 1 : sizeof(uint32);
			const uint64 NumWeightElements = WeightData ? uint64(WeightData->GetVertexDataSize()) / NumWeightElementBytes : 0;
			const uint64 NumClothMappingElements = uint64(LODData.ClothVertexBuffer.GetVertexDataSize()) / sizeof(FVector4f);
			const uint64 NumTypedViewElements = FMath::Max(FMath::Max(NumPositionElements, NumTangentElements), FMath::Max(NumWeightElements, NumClothMappingElements));

			if (NumTypedViewElements > MaxTypedViewElements)
			{
				return false;
			}
		}

		return true;
	}

	static bool CanServeInstancedRenderData(const FSkeletalMeshRenderData& RenderData)
	{
		return RenderData.HasUnifiedBoneMap() && CanServeRenderData(RenderData);
	}

	bool IsInstanceLODActive()
	{
		return GSkinningInstanceLOD != 0;
	}

	bool IsRasterCacheActive()
	{
		return GetBoneTransformAllocationMode() == EBoneTransformAllocationMode::Scene && IsInstanceLODActive();
	}

	bool IsRayTracingCacheEnabled()
	{
#if RHI_RAYTRACING
		return GSkinningCacheRayTracing != 0;
#else
		return false;
#endif
	}

	bool IsDeformationInputsActive()
	{
		if (GetBoneTransformAllocationMode() != EBoneTransformAllocationMode::Scene)
		{
			return false;
		}

		static constexpr uint64 MinDeformationInputViewElements = uint64(1) << 26;
		const uint64 MaxTypedViewElements = GetMaxTypedViewElements();
		const bool bHasTypedViewRange = MaxTypedViewElements >= MinDeformationInputViewElements;
		if (!bHasTypedViewRange)
		{
			UE_CALL_ONCE([MaxTypedViewElements]
			{
				UE_LOGF(LogSkeletalMesh, Log, "Skinning cache: morph targets and cloth stay on the mesh object, the device's typed buffer views hold %llu elements (%llu needed).",
					MaxTypedViewElements, MinDeformationInputViewElements);
			});
		}

		return bHasTypedViewRange;
	}

	bool IsInstancedSkinnedMeshSupported(ESkinCacheUsage Usage, EShaderPlatform ShaderPlatform)
	{
		const bool bUsesCache = (Usage == ESkinCacheUsage::Enabled) || (Usage != ESkinCacheUsage::Disabled && GSkinningCacheDefaultBehavior != 0);
		return IsRequired(ShaderPlatform) || (IsAvailable(ShaderPlatform) && bUsesCache);
	}

	bool IsRasterCacheLOD(ESkinCacheUsage ComponentUsage, ESkinCacheUsage AssetUsage, bool bIsIncludedByDefault)
	{
		if (ComponentUsage != ESkinCacheUsage::Auto)
		{
			return ComponentUsage == ESkinCacheUsage::Enabled;
		}

		if (AssetUsage != ESkinCacheUsage::Auto)
		{
			return AssetUsage == ESkinCacheUsage::Enabled;
		}

		return bIsIncludedByDefault;
	}

	ESkinningCacheMode GetInstancedSkinnedMeshMode(
		const FInstancedSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		bool bUsesSkeletonBatching,
		ERHIFeatureLevel::Type FeatureLevel)
	{
		const EShaderPlatform ShaderPlatform = GetFeatureLevelShaderPlatform(FeatureLevel);
		const bool bCacheCanServe = CanServeInstancedRenderData(RenderData) && !bUsesSkeletonBatching && RHISupportsManualVertexFetch(ShaderPlatform);

		if (bCacheCanServe)
		{
#if !UE_BUILD_SHIPPING
			const bool bDebugRequired = (GSkinningRasterCacheDebugRequire != 0) && IsAvailable(ShaderPlatform);
#else
			const bool bDebugRequired = false;
#endif
			if (bDebugRequired || IsRequiredForInstancedSkinnedMeshes(ShaderPlatform))
			{
				return ESkinningCacheMode::Required;
			}

			if (IsInstancedSkinnedMeshSupported(MeshDesc.InstancedSkinCacheUsage, ShaderPlatform))
			{
				return ESkinningCacheMode::Allowed;
			}

			return ESkinningCacheMode::Disabled;
		}

		if (IsRequiredForInstancedSkinnedMeshes(ShaderPlatform))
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
		bool bRequiresDeformationInputs)
	{
		const EShaderPlatform ShaderPlatform = GetFeatureLevelShaderPlatform(FeatureLevel);
		const bool bServesRenderData = !MeshDesc.bRenderStatic
			&& GetBoneTransformAllocationMode() == EBoneTransformAllocationMode::Scene
			&& IsAvailable(ShaderPlatform)
			&& CanServeRenderData(RenderData);

		if (!bServesRenderData)
		{
			return false;
		}

		const bool bIsSM5 = IsFeatureLevelSupported(ShaderPlatform, ERHIFeatureLevel::SM5);
		const bool bServesRecomputedTangents = IsRecomputeTangentsAvailable(ShaderPlatform);
		const bool bServesDeformationInputs = !bRequiresDeformationInputs
			|| (bIsSM5 && IsDeformationInputsActive() && UseGPUMorphTargets(FeatureLevel));

		for (int32 LODIndex = 0; LODIndex < RenderData.LODRenderData.Num(); ++LODIndex)
		{
			const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
			const bool bHasDeformation = LODData.HasClothData() || LODData.MorphTargetVertexInfoBuffers.GetNumMorphs() > 0;
			const bool bHasRecomputedTangents = LODData.RenderSections.ContainsByPredicate([](const FSkelMeshRenderSection& Section)
			{
				return Section.bRecomputeTangent;
			});
			const bool bIsServed = !MeshDesc.GetMeshDeformerInstanceForLOD(LODIndex)
				&& (!bHasDeformation || bServesDeformationInputs)
				&& (!bHasRecomputedTangents || bServesRecomputedTangents);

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

		const bool bRequiresDeformationInputs = true;
		if (!CanServeSkeletalMesh(MeshDesc, RenderData, FeatureLevel, bRequiresDeformationInputs))
		{
			return ESkinningCacheEligibility::None;
		}

		const bool bIsRequired = IsRequired(GetFeatureLevelShaderPlatform(FeatureLevel));
		const bool bIsIncludedByDefault = GSkinningCacheDefaultBehavior != 0;
		const USkinnedAsset* SkinnedAsset = MeshDesc.GetSkinnedAsset();

		for (int32 LODIndex = 0; LODIndex < RenderData.LODRenderData.Num(); ++LODIndex)
		{
			const FSkeletalMeshLODInfo* AssetLODInfo = SkinnedAsset ? SkinnedAsset->GetLODInfo(LODIndex) : nullptr;
			const ESkinCacheUsage AssetUsage = AssetLODInfo ? AssetLODInfo->SkinCacheUsage : ESkinCacheUsage::Auto;
			const ESkinCacheUsage ComponentUsage = MeshDesc.SkinCacheUsage.IsValidIndex(LODIndex) ? MeshDesc.SkinCacheUsage[LODIndex] : ESkinCacheUsage::Auto;

			if (bIsRequired || IsRasterCacheLOD(ComponentUsage, AssetUsage, bIsIncludedByDefault))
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
		const bool bRequiresDeformationInputs = false;
		const bool bIsRayTraced = CanServeSkeletalMesh(MeshDesc, RenderData, FeatureLevel, bRequiresDeformationInputs) && CanRayTraceSkeletalMesh(RenderData);
		return bIsRayTraced ? ESkinningCacheEligibility::RayTracing : ESkinningCacheEligibility::None;
	}

	bool CanRayTraceInstancedSkinnedMesh(const FSkeletalMeshRenderData& RenderData, bool bRenderStatic)
	{
		return !bRenderStatic && CanServeInstancedRenderData(RenderData) && IsRayTracingCacheActive();
	}
}
