// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "RenderGraphFwd.h"

namespace GaussianSplat
{
	// One proxy over the full view. Capacities are conservative CPU bounds, not GPU-visible counts.
	struct FRenderContext
	{
		uint32 SplatCapacity;
		uint32 ClusterCapacity;
		uint32 SplatIndexOffset;
		bool bGPUDriven;
	};

	struct FRenderBuffers
	{
		FRDGBufferRef ClusterIndices = nullptr;
		FRDGBufferRef ClusterCount = nullptr;
		FRDGBufferRef ShadedSplats = nullptr;
		FRDGBufferRef SplatCount = nullptr;
		FRDGBufferRef SortKeys[2] = {};
		FRDGBufferRef SortValues[2] = {};
		FRDGBufferRef GatheredSplats = nullptr;
		FRDGBufferRef ShadeIndirectArgs = nullptr;
		FRDGBufferRef DrawIndirectArgs = nullptr;

		// Logical allocation bytes for these buffers, before allocator alignment/aliasing.
		// Excludes resident assets, render targets, and GPUSort's shared internal resources.
		uint64 GetSizeInBytes() const;
	};
}
