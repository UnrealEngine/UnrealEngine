// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "RenderGraphFwd.h"

class FRDGBuilder;

namespace UE::MeshPartition::PCGScatteringData
{
	struct FScatteringDataOutputs
	{
		/** One uint4 { asuint(UVStart.x), asuint(UVStart.y), asuint(UVExtent), LayerIndex } per populated cell, compacted from the front. Zeroed past the live count. */
		FRDGBufferRef Seeds = nullptr;

		/** Single uint: total scattering thread count allocated (seed count * threads per group). */
		FRDGBufferRef NumThreads = nullptr;
	};

	/** Emits one scattering group seed per populated mask cell at each layer's target lod. TotalCells is the summed layer cell count (read back from PCGLayerInfo) and sizes both the dispatch and the seeds buffer. */
	PCGMESHPARTITIONINTEROPCOMPUTE_API FScatteringDataOutputs AddScatteringDataPass(FRDGBuilder& GraphBuilder, FRDGTextureRef MaskTexture, FRDGBufferRef LayerInfoBuffer, FRDGBufferRef TileCoordsBuffer, FIntPoint UnpaddedResolution, int32 TotalCells);
} // namespace UE::MeshPartition::PCGScatteringData
