// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MaterialCacheTagSceneData.h"
#include "VirtualTexturing.h"
#include "PrimitiveComponentId.h"

class IAllocatedVirtualTexture;
class FMaterialCacheVirtualProducer;
struct FVirtualTextureBuiltData;

struct FMaterialCacheVirtualTextureDescription
{
	/** Allow for a single shading pass over the full tile */
	bool bSharedShading = false;
	
	/** Desired/fine producer desc */
	FVTProducerDescription ProducerDesc;
		
	/** Physical memory layout of the cache */
	FMaterialCacheTagLayout TagLayout;

	/** Optional, pre-built streaming VT data for coarse mips. */
	FVirtualTextureBuiltData* StreamingVTData = nullptr;

	/** Number of coarse mip levels served by the streaming VT. */
	int32 StreamLowMips = 0;
};

struct FMaterialCacheVirtualTextureAllocation
{
	/** Reset backing handles */
	void ResetHandles()
	{
		VirtualTexture = nullptr;
		ProducerHandle = {};
		Producer = nullptr;
	}
	
	/** 
	 * Handle lifetime guaranteed up to allocator updates,
	 * invalidations handled by tag provider subscriptions.
	 */
	
	/** The currently allocated virtual texture */
	IAllocatedVirtualTexture* VirtualTexture = nullptr;
	
	/** The currently allocated producer */
	FMaterialCacheVirtualProducer* Producer = nullptr;
	FVirtualTextureProducerHandle ProducerHandle;
	
	FMaterialCacheVirtualTextureDescription Description;
	
	/** Stable allocation index */
	uint32_t AllocationIndex = 0;
};

ENGINE_API IVirtualTexture* CreateMaterialCacheStreamingProducer(
	IVirtualTexture* InProducer,
	FVirtualTextureBuiltData* InStreamingVTData,
	const FVTProducerDescription& InProducerDesc,
	int32 InStreamLowMips
);
