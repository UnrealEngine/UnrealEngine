// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ScenePrimitiveDataEngine.h"

class FInstanceSceneDataBuffers;
class FInstanceDataUpdateTaskInfo;
struct FInstanceDataBufferHeader;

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
	static inline const FInstanceSceneDataBuffers* GetDataBuffers(const auto& InstanceDatas, FPersistentPrimitiveIndex PersistentPrimitiveIndex)
	{
		if (InstanceDatas.Contains(PersistentPrimitiveIndex))
		{
			return InstanceDatas[PersistentPrimitiveIndex].GetDataBuffers();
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
	// Temporary dirty flag array (will be replaced with actual bounds, so named the same).
	FDataArrayDirty PrimitiveBounds;
	// Primitives queued to have their static meshes (re)built this scene update.
	FDataArrayDirty PendingAddStaticMeshes;
	// Primitives queued for FPrimitiveSceneInfo::AddToScene this scene update (added or re-added after transform/instance changes).
	FDataArrayDirty PendingAddToScene;

	TDataArraySparse<FPrimitiveInstanceData> InstanceData;

	// The data arrays are registered with the manager such that they can share the ID mapping & dirty state tracking.
	explicit FScenePrimitiveDataRenderer(SceneData::FDependencyManager& InDependencyManager);
};

