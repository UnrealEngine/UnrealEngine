// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkinningCacheEligibility.h"

#include "Animation/TransformProviderData.h"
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

static int32 GSkinningCacheLegacyFallback = 0;
static FAutoConsoleVariableRef CVarSkinningCacheLegacyFallback(
	TEXT("r.Skinning.Cache.LegacyFallback"),
	GSkinningCacheLegacyFallback,
	TEXT("Whether the skinning cache serves no mesh, so skinned meshes take their GPU skin cache or inline skinning paths. Instanced skinned meshes skin inline\n")
	TEXT("except where inline skinning shaders are not compiled for them, and ray trace their static geometry.\n")
	TEXT(" 0: the skinning cache serves the meshes it can (default)\n")
	TEXT(" 1: the skinning cache serves no mesh"),
	FConsoleVariableDelegate::CreateStatic(&RecreateRenderStates),
	ECVF_RenderThreadSafe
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
	TEXT("Ray trace skinned meshes with animated geometry from the skinning cache (sharing the dynamic geometry budget).\n")
	TEXT("When off, instanced meshes trace the static reference pose, single meshes that require the cache are not ray traced, and other ray traced meshes skip the cache."),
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
	return GetMode(Platform) == ESkinningCacheMode::Required;
}

bool UE::SkinningCache::IsRequiredForInstancedSkinnedMeshes(EShaderPlatform Platform)
{
	return IsRequired(Platform) && RHISupportsManualVertexFetch(Platform);
}

namespace UE::SkinningCache
{
	bool CanServeRenderData(const FSkeletalMeshRenderData& RenderData, uint32 MaxDispatchThreadGroups)
	{
		if (uint32(RenderData.LODRenderData.Num()) > INSTANCE_LOD_OVERRIDE_MAX_LODS)
		{
			return false;
		}

		// The cache sizes its LOD ranges by the last LOD with vertices (e.g. none when a mesh failed to load its LODs).
		if (RenderData.GetLastValidLODIdx() == INDEX_NONE)
		{
			return false;
		}

		if (!HasDeviceStorageBuffers(SKINNING_CACHE_SKIN_NUM_STORAGE_BUFFERS))
		{
			return false;
		}

		const bool bHasClothStorageBuffers = HasDeviceStorageBuffers(SKINNING_CACHE_CLOTH_SKIN_NUM_STORAGE_BUFFERS);
		const uint64 MaxDispatchVertices = uint64(MaxDispatchThreadGroups) * SKINNING_CACHE_THREAD_GROUP_SIZE;
		const uint64 MaxTypedViewElements = GetMaxTypedViewElements();

		for (const FSkeletalMeshLODRenderData& LODData : RenderData.LODRenderData)
		{
			if (LODData.HasClothData() && !bHasClothStorageBuffers)
			{
				return false;
			}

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

	bool CanServeInstancedRenderData(const FSkeletalMeshRenderData& RenderData, EBoneTransformStorageMode StorageMode, uint32 MaxDispatchThreadGroups)
	{
		const int32 NumLODs = RenderData.LODRenderData.Num();
		const bool bHasBoneMapStorage = StorageMode == EBoneTransformStorageMode::BoneMap;
		const bool bHasCompatibleLODLayout = RenderData.HasUnifiedBoneMap() || (NumLODs == 1);
		const bool bHasCompatibleLayout = (NumLODs > 0) && bHasBoneMapStorage && bHasCompatibleLODLayout;
		return bHasCompatibleLayout && CanServeRenderData(RenderData, MaxDispatchThreadGroups);
	}

	static bool IsLegacyFallbackActive()
	{
		return GSkinningCacheLegacyFallback != 0;
	}

	static bool IsIncludedByDefault()
	{
		return GetSkinCacheDefaultBehavior() == ESkinCacheDefaultBehavior::Inclusive;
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

	bool IsDeformationInputsSupported()
	{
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
		const bool bUsesCache = (Usage == ESkinCacheUsage::Enabled) || (Usage != ESkinCacheUsage::Disabled && IsIncludedByDefault());
		return IsRequired(ShaderPlatform) || (IsEnabled(ShaderPlatform) && bUsesCache);
	}

	bool HasValidSections(const FSkeletalMeshLODRenderData& LODData)
	{
		return LODData.RenderSections.ContainsByPredicate([](const FSkelMeshRenderSection& Section)
		{
			return Section.IsValid();
		});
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

	static bool CanServeInstancedMesh(const FInstancedSkinnedMeshSceneProxyDesc& MeshDesc, const FSkeletalMeshRenderData& RenderData, EBoneTransformStorageMode StorageMode)
	{
		const bool bUsesSkeletonBatching = MeshDesc.TransformProvider && MeshDesc.TransformProvider->UsesSkeletonBatching();
		return !bUsesSkeletonBatching && CanServeInstancedRenderData(RenderData, StorageMode, GRHIMaxDispatchThreadGroupsPerDimension.X);
	}

	ESkinningCacheMode GetInstancedSkinnedMeshMode(
		const FInstancedSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		EBoneTransformStorageMode StorageMode,
		ERHIFeatureLevel::Type FeatureLevel)
	{
		const EShaderPlatform ShaderPlatform = GetFeatureLevelShaderPlatform(FeatureLevel);
		const bool bCacheCanServe = CanServeInstancedMesh(MeshDesc, RenderData, StorageMode) && RHISupportsManualVertexFetch(ShaderPlatform);

		if (bCacheCanServe)
		{
#if !UE_BUILD_SHIPPING
			const bool bDebugRequired = (GSkinningRasterCacheDebugRequire != 0) && IsEnabled(ShaderPlatform);
#else
			const bool bDebugRequired = false;
#endif
			if (bDebugRequired || IsRequiredForInstancedSkinnedMeshes(ShaderPlatform))
			{
				return ESkinningCacheMode::Required;
			}

			if (!IsLegacyFallbackActive() && IsInstancedSkinnedMeshSupported(MeshDesc.InstancedSkinCacheUsage, ShaderPlatform))
			{
				return ESkinningCacheMode::Allowed;
			}

			return ESkinningCacheMode::Disabled;
		}

		if (IsRequiredForInstancedSkinnedMeshes(ShaderPlatform))
		{
			const FName AssetPath = MeshDesc.SkinnedAsset ? FName(MeshDesc.SkinnedAsset->GetPathName()) : NAME_None;

			// Mesh objects are created on parallel render state tasks and recreated often; report each asset once.
			static FCriticalSection ReportedAssetsLock;
			static TSet<FName> ReportedAssets;
			bool bIsAlreadyReported = false;
			{
				FScopeLock Lock(&ReportedAssetsLock);
				ReportedAssets.Add(AssetPath, &bIsAlreadyReported);
			}

			if (!bIsAlreadyReported)
			{
				UE_LOGF(LogSkeletalMesh, Error, "%ls: the instanced skinning cache cannot serve it (no LOD vertices, too many LODs or vertices, too few compute storage buffers on this device, incompatible bone transform layout, or skeleton batching), and this platform has no inline skinning shaders for instanced skinned meshes.",
					*AssetPath.ToString());
			}
		}

		return ESkinningCacheMode::Disabled;
	}

	ESkinningCacheEligibility GetInstancedRayTracingEligibility(
		const FInstancedSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		EBoneTransformStorageMode StorageMode,
		ERHIFeatureLevel::Type FeatureLevel)
	{
		if (MeshDesc.bRenderStatic || IsLegacyFallbackActive() || !IsRayTracingCacheActive() || !IsEnabled(GetFeatureLevelShaderPlatform(FeatureLevel)))
		{
			return ESkinningCacheEligibility::None;
		}

		if (!CanServeInstancedMesh(MeshDesc, RenderData, StorageMode))
		{
			return ESkinningCacheEligibility::None;
		}

		return ESkinningCacheEligibility::RayTracing;
	}

	static bool CanServeSkeletalMesh(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel,
		bool bRequiresDeformationInputs)
	{
		const EShaderPlatform ShaderPlatform = GetFeatureLevelShaderPlatform(FeatureLevel);
		const bool bServesRenderData = !IsLegacyFallbackActive()
			&& !MeshDesc.bRenderStatic
			&& GetBoneTransformAllocationMode() == EBoneTransformAllocationMode::Scene
			&& IsEnabled(ShaderPlatform)
			&& CanServeRenderData(RenderData, GRHIMaxDispatchThreadGroupsPerDimension.X);

		if (!bServesRenderData)
		{
			return false;
		}

		const bool bServesDeformationInputs = !bRequiresDeformationInputs || IsDeformationInputsSupported();

		for (int32 LODIndex = 0; LODIndex < RenderData.LODRenderData.Num(); ++LODIndex)
		{
			const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
			const bool bHasDeformation = LODData.HasClothData() || LODData.MorphTargetVertexInfoBuffers.GetNumMorphs() > 0;
			const bool bIsServed = !MeshDesc.GetMeshDeformerInstanceForLOD(LODIndex)
				&& (!bHasDeformation || bServesDeformationInputs);

			if (!bIsServed)
			{
				return false;
			}
		}

		return true;
	}

	static bool IsRayTraced(const FSkeletalMeshRenderData& RenderData)
	{
#if RHI_RAYTRACING
		static const IConsoleVariable* CVarSupportSkeletalMeshes = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Geometry.SupportSkeletalMeshes"));
		static const bool bSupportsSkeletalMeshes = CVarSupportSkeletalMeshes->GetInt() != 0;
		return RenderData.bSupportRayTracing && IsRayTracingAllowed() && bSupportsSkeletalMeshes;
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
		const bool bIsRayTraced = IsRayTraced(RenderData);
		const bool bRayTracesFromCache = bIsRayTraced && IsRayTracingCacheEnabled();
		if (bIsRayTraced && !bRayTracesFromCache && !bIsRequired)
		{
			return ESkinningCacheEligibility::None;
		}

		const bool bIsIncludedByDefault = IsIncludedByDefault();
		const USkinnedAsset* SkinnedAsset = MeshDesc.GetSkinnedAsset();

		for (int32 LODIndex = 0; LODIndex < RenderData.LODRenderData.Num(); ++LODIndex)
		{
			if (!HasValidSections(RenderData.LODRenderData[LODIndex]))
			{
				continue;
			}

			const FSkeletalMeshLODInfo* AssetLODInfo = SkinnedAsset ? SkinnedAsset->GetLODInfo(LODIndex) : nullptr;
			const ESkinCacheUsage AssetUsage = AssetLODInfo ? AssetLODInfo->SkinCacheUsage : ESkinCacheUsage::Auto;
			const ESkinCacheUsage ComponentUsage = MeshDesc.SkinCacheUsage.IsValidIndex(LODIndex) ? MeshDesc.SkinCacheUsage[LODIndex] : ESkinCacheUsage::Auto;

			if (bIsRequired || IsRasterCacheLOD(ComponentUsage, AssetUsage, bIsIncludedByDefault))
			{
				OutRasterLODMask |= uint16(1u << LODIndex);
			}
		}

		const ESkinningCacheEligibility Raster = (OutRasterLODMask != 0) ? ESkinningCacheEligibility::Raster : ESkinningCacheEligibility::None;
		const ESkinningCacheEligibility RayTracing = bRayTracesFromCache ? ESkinningCacheEligibility::RayTracing : ESkinningCacheEligibility::None;
		return Raster | RayTracing;
	}

	ESkinningCacheEligibility GetNaniteSkeletalMeshEligibility(
		const FSkinnedMeshSceneProxyDesc& MeshDesc,
		const FSkeletalMeshRenderData& RenderData,
		ERHIFeatureLevel::Type FeatureLevel)
	{
		const bool bRequiresDeformationInputs = false;
		const bool bIsRayTraced = CanServeSkeletalMesh(MeshDesc, RenderData, FeatureLevel, bRequiresDeformationInputs) && IsRayTraced(RenderData) && IsRayTracingCacheEnabled();
		return bIsRayTraced ? ESkinningCacheEligibility::RayTracing : ESkinningCacheEligibility::None;
	}

}
