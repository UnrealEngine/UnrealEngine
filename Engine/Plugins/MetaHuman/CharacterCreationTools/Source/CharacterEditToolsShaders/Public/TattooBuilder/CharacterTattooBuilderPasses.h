// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/ArrayView.h"
#include "Math/IntRect.h"
#include "Math/Vector2D.h"

// RenderCore
#include "RenderGraphFwd.h"

// RHI
#include "PixelFormat.h"

class FRHITexture;

#define UE_API CHARACTEREDITTOOLSSHADERS_API

/**
 * RDG pass helpers of the tattoo builder compositor. The shader classes are private to this module.
 *
 * Texture conventions (all square, Resolution x Resolution, top-left origin, V down):
 *  - Accum: (P.rgb, W) in TattooAccumFormat (RGBA16F), Max: M in TattooMaxFormat (R16F); both SRV + UAV + render targetable.
 *  - Ids: pixel-id map in TattooIdFormat (R32_UINT, y * Resolution + x + 1, 0 = not covered); SRV + UAV + render targetable.
 *  - Corners: structured buffer of FVector4f (TargetUV.xy, SourceUV.xy), 3 per triangle.
 * The CPU compositor of CharacterEditTools implements the same math; both must stay in sync.
 */
namespace UE::CharacterEditTools::Shaders
{
	/** Layers per accumulate dispatch (shader arrays and Artwork0..7 SRVs). */
	inline constexpr int32 MaxTattooLayersPerPass = 8;
	/** Maximum gutter width of a transfer, in pixels. */
	inline constexpr int32 MaxTattooGutterPixels = 16;

	inline constexpr EPixelFormat TattooAccumFormat = PF_FloatRGBA;
	inline constexpr EPixelFormat TattooMaxFormat = PF_R16F;
	inline constexpr EPixelFormat TattooIdFormat = PF_R32_UINT;

	/** One layer of an accumulate dispatch. */
	struct FTattooLayerPassParams
	{
		/** Centre in UV units. */
		FVector2f Center = FVector2f(0.5f, 0.5f);
		/** Size in UV units (> 0). */
		FVector2f Size = FVector2f(1.0f, 1.0f);
		/** Clockwise on screen (V down), radians. */
		float AngleRadians = 0.0f;
		/** Multiplies the artwork alpha. */
		float Opacity = 1.0f;
		/** Linear-sampled artwork SRV (sRGB decoded by the view). Must be valid. */
		FRHITexture* Artwork = nullptr;
	};

	/** True if the tattoo compositor shaders are compiled and usable on the current RHI (SM5, not the null RHI). */
	UE_API bool IsTattooBuilderShadersAvailable();

	/**
	 * Pixel rect covering every pixel centre of a rotated layer rectangle, from its half extents
	 * rx = (|cos| w + |sin| h) / 2, ry = (|sin| w + |cos| h) / 2, padded by one pixel and clipped to
	 * [0, Resolution)^2. Empty (Area() == 0) when the layer is fully outside the atlas.
	 */
	UE_API FIntRect GetTattooLayerPixelRect(const FVector2f& InCenter, const FVector2f& InSize, float InAngleRadians, int32 InResolution);

	/** Creates the Accum (P/W) and Max (M) textures of a surface. */
	UE_API void CreateTattooAccumulators(FRDGBuilder& GraphBuilder, int32 InResolution, const TCHAR* InName, FRDGTextureRef& OutAccum, FRDGTextureRef& OutMax);

	/** Creates a pixel-id map (not cleared). */
	UE_API FRDGTextureRef CreateTattooIdMap(FRDGBuilder& GraphBuilder, int32 InResolution, const TCHAR* InName);

	/** MainClearCS: Accum = 0, Max = 0 over the whole texture. */
	UE_API void AddTattooClearPass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax);

	/** MainClearCS over InRect only (clipped to the texture; dirty-rect updates). */
	UE_API void AddTattooClearPass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax, const FIntRect& InRect);

	/**
	 * MainAccumulateCS: composites up to MaxTattooLayersPerPass layers, bottom to top, into Accum/Max over Rect only
	 * (8x8 groups from Rect.Min). Pixels outside Rect are untouched, so Rect must contain every layer's pixel rect.
	 */
	UE_API void AddTattooAccumulatePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax, const FIntRect& InRect,
		TConstArrayView<FTattooLayerPassParams> InLayers);

	/** MainResolveCS: Color = (W > 0 ? P / W : 0, M), Alpha = (M, M, M, M). Color and Alpha need UAVs (any float format). */
	UE_API void AddTattooResolvePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax, FRDGTextureRef InColor, FRDGTextureRef InAlpha);

	/**
	 * MainResolveCS over InRect only (clipped to the smallest extent); pixels of Color/Alpha outside it are untouched. bInColorSRGB:
	 * Color is an 8-bit UNORM texture holding the bytes of an sRGB colour map, so RGB is written sRGB-encoded (A stays linear).
	 */
	UE_API void AddTattooResolvePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax, FRDGTextureRef InColor, FRDGTextureRef InAlpha,
		const FIntRect& InRect, bool bInColorSRGB = false);

	/**
	 * MainCoverageVS/PS: clears Ids to 0 and rasterises the triangles of Corners at their source (bUseSourceUV) or target UVs,
	 * writing each covered pixel's own id.
	 */
	UE_API void AddTattooCoveragePass(FRDGBuilder& GraphBuilder, FRDGBufferRef InCorners, int32 InNumTriangles, bool bInUseSourceUV, FRDGTextureRef InIds);

	/**
	 * MainDilateCS x Steps (clamped to MaxTattooGutterPixels): each uncovered pixel takes the id of its first covered
	 * 4-neighbour in the order (-1,0), (1,0), (0,-1), (0,1). Ping-pongs; returns the final map
	 * (Ids itself when Steps <= 0).
	 */
	UE_API FRDGTextureRef AddTattooDilatePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InIds, int32 InSteps);

	/** MainGatherCS: Out = Source at the pixel Ids maps to, 0 where Ids is 0. */
	UE_API void AddTattooGatherPass(FRDGBuilder& GraphBuilder, FRDGTextureRef InIds, FRDGTextureRef InSourceAccum, FRDGTextureRef InSourceMax,
		FRDGTextureRef OutAccum, FRDGTextureRef OutMax);

	/** MainGatherCS over InRect only (clipped to the map); pixels of Out outside it are untouched. */
	UE_API void AddTattooGatherPass(FRDGBuilder& GraphBuilder, FRDGTextureRef InIds, FRDGTextureRef InSourceAccum, FRDGTextureRef InSourceMax,
		FRDGTextureRef OutAccum, FRDGTextureRef OutMax, const FIntRect& InRect);

	/**
	 * MainGatherResolveCS: MainGatherCS then MainResolveCS in one pass, over InRect (clipped to the map), writing Color/Alpha
	 * directly (no padded intermediate). Color and Alpha need UAVs and the size of Ids. Same output as gather + resolve.
	 * bInColorSRGB: as AddTattooResolvePass.
	 */
	UE_API void AddTattooGatherResolvePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InIds, FRDGTextureRef InSourceAccum, FRDGTextureRef InSourceMax,
		FRDGTextureRef InColor, FRDGTextureRef InAlpha, const FIntRect& InRect, bool bInColorSRGB = false);

	/**
	 * MainTransferVS/PS: clears OutAccum/OutMax and rasterises the triangles at their target UVs, sampling SourceAccum/SourceMax
	 * bilinearly at the interpolated source UV clamped to half a texel.
	 */
	UE_API void AddTattooTransferPass(FRDGBuilder& GraphBuilder, FRDGBufferRef InCorners, int32 InNumTriangles, FRDGTextureRef InSourceAccum,
		FRDGTextureRef InSourceMax, FRDGTextureRef OutAccum, FRDGTextureRef OutMax);

	/**
	 * MainTransferVS/PS limited to InRect (clipped; dirty-rect updates): the rect of OutAccum/OutMax is cleared, then every triangle
	 * is rasterised scissored to it. Pixels outside InRect are untouched. The whole map gives the pass above.
	 */
	UE_API void AddTattooTransferPass(FRDGBuilder& GraphBuilder, FRDGBufferRef InCorners, int32 InNumTriangles, FRDGTextureRef InSourceAccum,
		FRDGTextureRef InSourceMax, FRDGTextureRef OutAccum, FRDGTextureRef OutMax, const FIntRect& InRect);
}

#undef UE_API
