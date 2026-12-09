// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/MathFwd.h"
#include "RenderGraphFwd.h"

class FRDGBuilder;

namespace UE::MeshPartition::PCGLayerInfo
{
	struct FLayerInfoOutputs
	{
		/** One int2 { TargetLod, MaxCellCount } per layer (mask slice). TargetLod is -1 for empty layers. */
		FRDGBufferRef LayerInfo = nullptr;

		/** Single uint: sum of MaxCellCount over all layers. */
		FRDGBufferRef TotalMaxNumCells = nullptr;
	};

	/** Per layer, derives the target scattering LOD and cell count (tile-sparse at lods <= 3, dense over the coarse grid above) from density, texel size (cm) and the Max-mipped mask. DebugLayerIndex >= 0 restricts output to that layer; all others are marked empty. */
	PCGMESHPARTITIONINTEROPCOMPUTE_API FLayerInfoOutputs AddLayerInfoPass(FRDGBuilder& GraphBuilder, FRDGTextureRef MaskTexture, FRDGBufferRef LayerDataBuffer, FRDGBufferRef TexelSizeBuffer, FRDGBufferRef NumTilesBuffer, FIntPoint UnpaddedResolution, int32 DebugLayerIndex = -1);
} // namespace UE::MeshPartition::PCGLayerInfo
