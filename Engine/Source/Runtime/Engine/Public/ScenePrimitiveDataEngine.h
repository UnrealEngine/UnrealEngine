// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ScenePrimitiveId.h"
#include "SceneData.h"
#include "SceneData/SceneDataId.h"

struct FInstanceDataAllocation
{
	/** Offset into the scene's instance scene data buffer, when GPUScene is enabled. */
	int32 InstanceSceneDataOffset = INDEX_NONE;

	/** Number of entries in the scene's instance scene data buffer. */
	int32 NumInstanceSceneDataEntries = 0;

	/** Offset into the scene's instance payload data buffer, when GPUScene is enabled. */
	int32 InstancePayloadDataOffset = INDEX_NONE;

	/** Number of float4 payload data values per instance */
	uint32 InstancePayloadDataStride : 23 = 0;
	uint32 InstancePayloadExtensionSize : 8 = 0;
	uint32 bInstanceDataIsGPUOnly : 1 = false;
};

/**
 * Alias for the specialized type, for declaring data arrays linked to this manager.
 */
using FScenePrimitiveData = SceneData::TDataManager<SceneData::FPrimitiveId>;

/**
 * Scene data manager for any data that needs to be accessible at Engine module scope. The intention is to solve backwards compatibility for components and features implemented inside the Engine module.
 * By default data should go into the Renderer private module or into a scene extension.
 */
class FScenePrimitiveDataEngine : public FScenePrimitiveData
{
public:
	// Data arrays ~ components. 
	/** Instance data allocations are used in the Engine module. */
	TDataArrayDirect<FInstanceDataAllocation> InstanceDataAllocations;
		
	// The data arrays are registered with the manager such that they can share the ID mapping & dirty state tracking.
	explicit FScenePrimitiveDataEngine(SceneData::FLifetimeDomain& InLifetimeDomain)
		: FScenePrimitiveData(InLifetimeDomain)
		, InstanceDataAllocations(*this)
	{
	}
};
