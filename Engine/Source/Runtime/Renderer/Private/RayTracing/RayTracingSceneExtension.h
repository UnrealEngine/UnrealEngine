// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"

#if RHI_RAYTRACING

#include "SceneExtensions.h"
#include "ScenePrimitiveDataRenderer.h"
#include "ScenePrivateBase.h"
#include "PrimitiveSceneProxy.h"
#include "RayTracing/RayTracingInstanceMask.h"
#include "RayTracing/RayTracingScene.h"
#include "RayTracing/RayTracingShaderBindingTable.h"
#include "RayTracingGeometryManagerTypes.h"
#include "RayTracingMeshDrawCommands.h"
#include "RenderGraphFwd.h"
#include "Templates/PimplPtr.h"

class FRayTracingDynamicGeometryUpdateManager;
class FRHIRayTracingShader;
class FSceneRenderer;
struct FLumenSceneFrameTemporaries;
enum class ERHIPipeline : uint8;

namespace RayTracing
{
	struct FGatherInstancesTaskData;
}

class FRayTracingSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FRayTracingSceneExtension);

public:
	struct FPrimitiveRayTracingData
	{
		bool bDrawInGame : 1 = false;
		bool bRayTracingFarField : 1 = false;
		bool bRetainWhileHidden : 1 = false;
		bool bIsVisibleInSceneCaptures : 1 = false;
		bool bIsVisibleInSceneCapturesOnly : 1 = false;
		bool bHasRayTracingRepresentation : 1 = false;
		uint8 LightingChannelMask : 3 = 0;
		ERayTracingProxyType ProxyGeometryType = ERayTracingProxyType::None;
		RayTracing::FGeometryGroupHandle RayTracingGeometryGroupHandle;
	};
	static_assert(sizeof(FPrimitiveRayTracingData) == 8, "Increasing the size of FPrimitiveRayTracingData will negatively affect performance of ray tracing instance gathering.");

	/** Aggregate bounds for all primitives which share a ray tracing group id. */
	struct FRayTracingCullingGroup
	{
		FBoxSphereBounds Bounds;
		float MinDrawDistance = 0.0f;
		TArray<SceneData::FPrimitiveId> Primitives;
	};

	struct FRayTracingPersistentSBTState
	{
		struct FTrackedSBT
		{
			FRayTracingPipelineState* LastValidPipelineState = nullptr;
			FRayTracingPersistentShaderBindingTableID ID = INDEX_NONE;
			bool bUsedThisFrame = false;

			void Reset()
			{
				LastValidPipelineState = nullptr;
				ID = INDEX_NONE;
				bUsedThisFrame = false;
			}
		};

		FTrackedSBT MaterialSBT;
		FTrackedSBT PathTracingSBT;
		FTrackedSBT InlineSBT;
	};

	explicit FRayTracingSceneExtension(FScene& InScene);

	static bool ShouldCreateExtension(FScene& Scene);
	virtual void InitExtension(FScene& InScene) override;
	virtual ISceneExtensionUpdater* CreateUpdater() override;

	FRayTracingScene& GetHeterogeneousVolumesRayTracingScene()
	{
		return HeterogeneousVolumesRayTracingScene;
	}

	FRayTracingDynamicGeometryUpdateManager* GetDynamicGeometryUpdateManager()
	{
		return DynamicGeometryUpdateManager.Get();
	}

	/** GroupId must be a valid id read from PrimitiveRayTracingGroupIds. */
	const FRayTracingCullingGroup& GetCullingGroup(Experimental::FHashElementId GroupId) const
	{
		return CullingGroups.GetByElementId(GroupId).Value;
	}

	void ApplyWorldOffset(const FVector& InOffset);

	void EndFrame();

	void DispatchWorldUpdates(
		FRDGBuilder& GraphBuilder,
		FSceneRenderer& SceneRenderer,
		FRDGBufferRef& OutDynamicGeometryScratchBuffer,
		ERHIPipeline ResourceAccessPipelines);

	void SetupRenderingData(
		FRDGBuilder& GraphBuilder,
		FSceneRenderer& SceneRenderer,
		const FLumenSceneFrameTemporaries& LumenFrameTemporaries,
		RayTracing::FGatherInstancesTaskData& RayTracingGatherInstancesTaskData);

	FScenePrimitiveData::FDataArrayDirty CachedRayTracingData;

	FScenePrimitiveData::TDataArrayDirect<FPrimitiveRayTracingData> PrimitiveRayTracingDatas;
	FScenePrimitiveData::TDataArrayDirect<bool> RelevantToPathTracing;

	// Written from the ParallelFor in FPrimitiveSceneInfo::CacheRayTracingPrimitives, so this is a plain array rather than a SceneData array.
	// TODO: consider switching to SceneData array, once write views are safe to write from parallel loops.
	TPrimitiveIdBasedArray<ERayTracingPrimitiveFlags> PrimitiveRayTracingFlags;

	// Cached FHashElementId into CullingGroups, refreshed only when a primitive is added.
	// That is sufficient because a group entry is destroyed (and its element id recycled) only when its last member primitive is removed,
	// so no live primitive can hold a recycled id.
	FScenePrimitiveData::TDataArrayDirect<Experimental::FHashElementId> PrimitiveRayTracingGroupIds;

	FRayTracingMeshCommandStorage CachedRayTracingMeshCommands;
	FRayTracingPipelineStateSignature LastRayTracingMaterialPipelineSignature;
	FRayTracingShaderBindingTable RayTracingSBT;
	FRayTracingPersistentSBTState RayTracingPersistentSBTState;
	ERayTracingType CachedRayTracingMeshCommandsType = ERayTracingType::RayTracing;
	bool bCachedRayTracingExcludeDecals = false;
	bool bLastFrameUsedFallback = false;

#if DO_CHECK
	void CheckPrimitiveRayTracingData(SceneData::FPrimitiveId ScenePrimitiveId) const;
#endif

private:
	friend class FRayTracingSceneExtensionUpdater;

	void ReleaseUnusedPersistentSBTs();

	void GatherRayGenShaders(
		const FSceneRenderer& SceneRenderer,
		const FLumenSceneFrameTemporaries& LumenFrameTemporaries,
		bool bIsPathTracing,
		TArray<FRHIRayTracingShader*>& OutRayGenShaders) const;

	void SetupPipelineStatesAndSBT(
		FRDGBuilder& GraphBuilder,
		FSceneRenderer& SceneRenderer,
		const FLumenSceneFrameTemporaries& LumenFrameTemporaries,
		bool bAnyInlineHardwareRayTracingPassEnabled,
		bool& bOutIsUsingFallbackRTPSO);

	FRayTracingScene HeterogeneousVolumesRayTracingScene;

	// Keyed by FPrimitiveSceneProxy::GetRayTracingGroupId().
	Experimental::TRobinHoodHashMap<int32, FRayTracingCullingGroup> CullingGroups;

	TPimplPtr<FRayTracingDynamicGeometryUpdateManager> DynamicGeometryUpdateManager;
};

#endif // RHI_RAYTRACING
