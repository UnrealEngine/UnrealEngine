// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderGraphFwd.h"

class FRDGBuilder;

namespace UE::MeshPartition::PCGGrassMask
{
	/** Writes 1 to each output texel inside the position mask whose 3x3 grass map neighbourhood has any weight, 0 otherwise. Clears the output then dispatches one 8x8 group per (tile, slice) via indirect args composed from the GPU tile count. TileCoords/NumTiles as produced by PCGCollectMaskTiles. */
	PCGMESHPARTITIONINTEROPCOMPUTE_API bool AddGrassMaskSparsePass(FRDGBuilder& GraphBuilder, FRDGTextureRef GrassMapsTexture, FRDGTextureRef PositionMaskTexture, FRDGTextureRef OutputMaskTexture, FRDGBufferRef TileCoordsBuffer, FRDGBufferRef NumTilesBuffer);
} // namespace UE::MeshPartition::PCGGrassMask
