// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Logging/LogMacros.h"
#include "Math/Color.h"
#include "Math/IntRect.h"

class FRHICommandListImmediate;
class FRHITexture;

DECLARE_LOG_CATEGORY_EXTERN(LogMeshPaintGpu, Log, All);

namespace UE::MeshPaintingGpu
{
	/** False without a GPU that can run the paint shaders, for example in a commandlet or with -nullrhi. */
	bool CanRunGpuBackend();

	/**
	 * Reads a rect of mip 0 back from the GPU and waits for it. Texels are returned row by row, as stored (no gamma conversion).
	 * Supports the formats the paint backend uses: PF_R32_FLOAT, PF_A32B32G32R32F, PF_A16B16G16R16 and PF_R8G8.
	 */
	void ReadTextureRect_RenderThread(FRHICommandListImmediate& InOutRHICmdList, FRHITexture* InTexture, FIntRect const& InRect, TArray<FLinearColor>& OutTexels);

	/** Game thread version of ReadTextureRect_RenderThread. Blocks on the render thread. */
	TArray<FLinearColor> ReadTextureRect(FRHITexture* InTexture, FIntRect const& InRect);

	/** Reads all of mip 0. */
	TArray<FLinearColor> ReadTexture(FRHITexture* InTexture);
}
