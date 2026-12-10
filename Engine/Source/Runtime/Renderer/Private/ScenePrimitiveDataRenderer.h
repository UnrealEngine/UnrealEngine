// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ScenePrimitiveDataEngine.h"
#include "PrimitiveSceneInfo.h"

class FInstanceSceneDataBuffers;
class FInstanceDataUpdateTaskInfo;
struct FInstanceDataBufferHeader;

/**
 * Bounding information used to cull primitives in the scene.
 */
struct FPrimitiveBounds
{
	FBoxSphereBounds BoxSphereBounds;
	/** Minimum draw distance for the primitive. */
	float MinDrawDistance;
	/** Maximum draw distance for the primitive. */
	float MaxDrawDistance;
	/** Maximum cull distance for the primitive. This is only different from the MaxDrawDistance for HLOD.*/
	float MaxCullDistance;
};

/**
 * Precomputed primitive visibility ID.
 */
struct FPrimitiveVisibilityId
{
	/** Index in to the byte where precomputed occlusion data is stored. */
	int32 ByteIndex;
	/** Mask of the bit where precomputed occlusion data is stored. */
	uint8 BitMask;
};

struct FPrimitiveInstanceData
{
	/**
	 * Waits for (potential) instance update to produce the data, to avoid a sync, use GetInstanceDataHeader().
	 */
	const FInstanceSceneDataBuffers* GetDataBuffers() const;
	FInstanceDataBufferHeader GetHeader() const;

	const FInstanceSceneDataBuffers* BuffersInternal = nullptr;
	FInstanceDataUpdateTaskInfo* UpdateTaskInfo = nullptr;

	// Helper function to get the data item from the sparse data array and return null if it does not exist
	static inline const FInstanceSceneDataBuffers* GetDataBuffers(const auto& InstanceDatas, SceneData::FPrimitiveId ScenePrimitiveId)
	{
		if (InstanceDatas.Contains(ScenePrimitiveId))
		{
			return InstanceDatas[ScenePrimitiveId].GetDataBuffers();
		}

		return nullptr;
	}
};

/**
 * Scene primitive data array declarations visible in the Renderer.
 * Intended for "built-in" data. If it is specific to a scene extension, it should be owned in the extension.
 */
class FScenePrimitiveDataRenderer : public FScenePrimitiveDataEngine
{
public:
	// Dirty flag arrays, used to track dirty state that has no corresponding data arrays.
	FDataArrayDirty GPUSceneDirty;
	// Primitives queued to have their static meshes (re)built this scene update.
	FDataArrayDirty PendingAddStaticMeshes;
	// Primitives queued for FPrimitiveSceneInfo::AddToScene this scene update (added or re-added after transform/instance changes).
	FDataArrayDirty PendingAddToScene;
	// Marked if changed by FScene::UpdatePrimitivesIsDrawn_RenderThread (runs between scene updates).
	FDataArrayDirty IsDrawnChanged;
	// Primitives whose LightingChannelMask changed.
	FDataArrayDirty LightingChannelMask;
	// Primitives whose cached static mesh state (draw commands, Nanite bins, ray tracing) must be rebuilt.
	// The marks are locked partway through the scene update, once the consumers start reading them.
	FDataArrayDirty PrimitivesNeedingStaticMeshUpdate;
	// Primitives whose uniform buffer must be rebuilt during next scene update. Locked-and-accumulating after the drain, so late marks carry over.
	FDataArrayDirty PrimitivesNeedingUniformBufferUpdate;

	// Core per-primitive data, keyed by persistent primitive index; iteration over these arrays is guided by the allocated-id mask.
	TDataArrayDirect<FPrimitiveSceneInfo*> SceneInfos;
	TDataArrayDirect<FPrimitiveSceneProxy*> PrimitiveSceneProxies;
	TDataArrayDirect<FMatrix> Transforms;
	TDataArrayDirect<FPrimitiveBounds> PrimitiveBounds;
	/** Occlusion bounds used only when custom, otherwise use PrimitiveBounds + CustomOcclusionBoundsSlacks */
	TDataArraySparse<FBoxSphereBounds> CustomOcclusionBounds;
	TDataArraySparse<float>	CustomOcclusionBoundsSlacks;
	/** See EOcclusionFlags. */
	TDataArrayDirect<uint8> OcclusionFlags;
	TDataArrayDirect<FPrimitiveFlagsCompact> PrimitiveFlagsCompact;
	TDataArrayDirect<FPrimitiveComponentId> PrimitiveComponentIds;
	TDataArrayDirect<FPrimitiveVisibilityId> VisibilityIds;
	/** True for primitives that may skip most culling and relevancy work (see r.Visibility.SkipAlwaysVisible). */
	TDataArrayDirect<bool> AlwaysVisible;

	TDataArraySparse<FPrimitiveInstanceData> InstanceData;

	// The data arrays are registered with the manager such that they can share the ID mapping & dirty state tracking.
	explicit FScenePrimitiveDataRenderer(SceneData::FLifetimeDomain& InLifetimeDomain);
};

/**
 * Recomputes and stores the occlusion flags for a primitive.
 */
void UpdatePrimitiveOcclusionFlags(const FScene& Scene, SceneData::FPrimitiveId ScenePrimitiveId, FScenePrimitiveData::TReadViewDirect<FPrimitiveSceneProxy*>& PrimitiveSceneProxies, FScenePrimitiveData::TWriteViewDirect<uint8>& OcclusionFlagsRW);

