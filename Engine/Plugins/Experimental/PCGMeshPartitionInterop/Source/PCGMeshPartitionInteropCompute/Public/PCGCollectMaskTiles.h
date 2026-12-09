// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderGraphFwd.h"

class FRDGBuilder;

namespace UE::MeshPartition::PCGCollectMaskTiles
{
	struct FCollectMaskTilesOutputs
	{
		/** One int2 per texel in the selected mip whose mask value > 0. Order is arbitrary (atomic append). */
		FRDGBufferRef TileCoords = nullptr;

		/** uint3 laid out as indirect dispatch args: { Count, 1, 1 }. Element 0 is the number of coords appended. */
		FRDGBufferRef TileCount = nullptr;
	};

	/** Appends the coordinates of every texel with mask value > 0 in the given mip of the mask texture. */
	PCGMESHPARTITIONINTEROPCOMPUTE_API FCollectMaskTilesOutputs AddCollectMaskTilesPass(FRDGBuilder& GraphBuilder, FRDGTextureRef MaskTexture, uint32 MipLevel);
} // namespace UE::MeshPartition::PCGCollectMaskTiles
