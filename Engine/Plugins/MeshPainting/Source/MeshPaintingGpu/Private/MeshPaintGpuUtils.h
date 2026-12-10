// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "Logging/LogMacros.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "PixelFormat.h"

class FRHICommandListImmediate;
class FRHITexture;

DECLARE_LOG_CATEGORY_EXTERN(LogMeshPaintGpu, Log, All);

namespace UE::MeshPaintingGpu
{
	/** False without a GPU that can run the paint shaders. */
	bool CanRunGpuBackend();

	/** The format of the working texture and the stroke layer color for a source, given what the GPU can load through an unordered access view. */
	EPixelFormat ChooseWorkingTextureFormat(const bool bInFloatSource, const bool bInHasUnorm16TypedUAVLoad, const bool bInHasFloat32TypedUAVLoad);

	/** ChooseWorkingTextureFormat for the capabilities of this GPU. Call it once the RHI is initialized. */
	EPixelFormat GetWorkingTextureFormat(const bool bInFloatSource);

	/**
	 * The format of the stroke layer mask for a working texture format: 16 bit unorm with a 16 bit unorm working texture,
	 * float with a float one. The mask is never coarser than the working texture, and the two are unorm or float together.
	 */
	EPixelFormat GetLayerMaskFormat(const EPixelFormat InWorkingFormat);

	/**
	 * Reads a rect of mip 0 back from the GPU and waits for it. Texels are returned row by row, as stored (no gamma conversion).
	 * Supports the formats the paint backend uses: PF_R32_FLOAT, PF_A32B32G32R32F, PF_A16B16G16R16, PF_G16 and PF_R8G8.
	 */
	void ReadTextureRect_RenderThread(FRHICommandListImmediate& InOutRHICmdList, FRHITexture* InTexture, FIntRect const& InRect, TArray<FLinearColor>& OutTexels);

	/**
	 * ReadTextureRect_RenderThread for the same rect of two textures, with one wait for the GPU.
	 * InSecondTexture can be null, and OutSecondTexels is then empty.
	 */
	void ReadTextureRects_RenderThread(FRHICommandListImmediate& InOutRHICmdList, FRHITexture* InFirstTexture, FRHITexture* InSecondTexture, FIntRect const& InRect, TArray<FLinearColor>& OutFirstTexels, TArray<FLinearColor>& OutSecondTexels);

	/** Game thread version of ReadTextureRect_RenderThread. Blocks on the render thread. */
	TArray<FLinearColor> ReadTextureRect(FRHITexture* InTexture, FIntRect const& InRect);

	/** Reads all of mip 0. */
	TArray<FLinearColor> ReadTexture(FRHITexture* InTexture);

	/**
	 * Rectangles in texels to flush from a virtual texture after the set tiles changed. They cover every set tile, grown by
	 * InBorderTexels and clamped to the texture, and stay inside the pages that hold a set tile.
	 * InTiles holds one bit per tile of InTileSize texels, index x + y * tiles per row.
	 */
	void BuildPageFlushRects(TBitArray<> const& InTiles, const FIntPoint InTextureSize, const int32 InTileSize, const int32 InPageSize, const int32 InBorderTexels, TArray<FIntRect>& OutRects);

	/** Number of mip 0 pages a virtual texture flush of these rectangles would reproduce. */
	int32 CountPagesReproducedByFlush(TConstArrayView<FIntRect> InRects, const FIntPoint InTextureSize, const int32 InPageSize, const int32 InPageBorderTexels);
}
