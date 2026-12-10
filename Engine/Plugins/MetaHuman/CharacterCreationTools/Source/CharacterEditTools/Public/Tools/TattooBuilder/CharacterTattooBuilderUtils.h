// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/Float16Color.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "RHITypes.h"
#include "UObject/NameTypes.h"

#define UE_API CHARACTEREDITTOOLS_API

class FTextureRenderTargetResource;
struct FCharacterTattooBuilderState;
struct FCharacterTattooBuilderUVPlacement;

/**
 * 2D UV geometry shared by the surface-data builders (editor) and the runtime (prototype uv_audit.py). Doubles throughout,
 * with the prototype's exact operation order so results (and digests built from them) match.
 */
namespace UE::CharacterEditTools::Tattoo::Geometry
{
	/** |shoelace| / 2 (prototype _area). Fewer than 3 points give 0. */
	UE_API double PolygonArea(TConstArrayView<FVector2d> InPolygon);

	/** Sutherland–Hodgman clip of InSubject by convex InClip (uv_audit.intersection, same inclusive >= 0 rule, no dedupe). */
	UE_API void ClipConvex(TConstArrayView<FVector2d> InSubject, TConstArrayView<FVector2d> InClip, TArray<FVector2d>& OutPolygon);

	/** Barycentric of InPoint in InDst applied to InSrc (uv_audit.mapped; InDst must be non-degenerate). */
	UE_API FVector2d MapBarycentric(const FVector2d& InPoint, const FVector2d (&InDst)[3], const FVector2d (&InSrc)[3]);
}

/**
 * UV-canvas interaction math, shared by the UV canvas and the tool's picking (port of the prototype's
 * TattooUVInteraction.h and TattooLayerSelection.h). Coordinates are the unit atlas with V down. View navigation and
 * guides never enter the recipe.
 */
namespace UE::CharacterEditTools::Tattoo::UVUtils
{
	/** Rotates InPoint by InDegrees in the V-down canvas (clockwise on screen): (c*x - s*y, s*x + c*y). */
	UE_API FVector2D Rotate(const FVector2D& InPoint, double InDegrees);

	/** Canvas position of a handle given in layer-local [0,1]² (corners, edge mids, centre). */
	UE_API FVector2D HandlePoint(const FVector2D& InCenter, const FVector2D& InSize, double InDegrees, const FVector2D& InHandle);

	/**
	 * Resize about the centre (opposite handle not fixed). Each axis is clamped to [InMinSize, InMaxSize] (prototype .005..2).
	 * With bInAspectLocked the dominant-axis scale preserves aspect when the current ratio fits that range; otherwise each axis is clamped.
	 */
	UE_API FVector2D Resize(const FVector2D& InCenter, const FVector2D& InSize, double InDegrees, const FVector2D& InHandle,
		const FVector2D& InPointerUV, bool bInAspectLocked, double InMinSize = 0.005, double InMaxSize = 2.0);

	/** Whether UV lies in the rotated rectangle (|Rotate(UV - C, -deg)| <= Size/2). Transparent pixels count (prototype). */
	UE_API bool Contains(const FCharacterTattooBuilderUVPlacement& InPlacement, const FVector2D& InUV);

	/** Axis-aligned bounds of the rotated rectangle. */
	UE_API FBox2D Bounds(const FCharacterTattooBuilderUVPlacement& InPlacement);

	/**
	 * Topmost (last in the stack) visible UV layer of InSurface whose rectangle Contains InUV (port of
	 * TattooLayerSelection::AtUV). Opacity-0 layers still hit, hidden ones and layers with a non-positive size don't.
	 * Invalid Guid when none (or InUV is NaN). UCharacterEditTattooBuilderTool::FindUVLayerAt uses it.
	 */
	UE_API FGuid FindTopmostUVLayer(const FCharacterTattooBuilderState& InState, FName InSurface, const FVector2D& InUV);

	/** One positive-area overlap of two target-UV triangles (uv_audit.overlaps report entry). */
	struct FUVOverlap
	{
		/** Triangle indices, TriangleA < TriangleB. */
		int32 TriangleA = INDEX_NONE;
		int32 TriangleB = INDEX_NONE;
		/** Area of the target-UV intersection polygon. */
		double Area = 0.0;
		/** Max per-axis difference of the two triangles' source UVs at the polygon corners (prototype max_source_uv_disagreement). */
		double MaxSourceDisagreement = 0.0;
		/** Bounds of both triangles' source UVs at the polygon corners (prototype source_bounds). */
		FBox2d SourceBounds = FBox2d(ForceInit);
	};

	/** uv_audit.overlaps: positive-area (> 1e-12) target-UV overlaps, bounded 128-cell grid with an AABB fallback for oversized UV ranges; pairs sorted. */
	UE_API void FindUVOverlaps(TConstArrayView<FVector2d> InSourceUVs, TConstArrayView<FVector2d> InTargetUVs, TArray<FUVOverlap>& OutOverlaps);
}

/**
 * Format-aware CPU readback of a tattoo output map: the outputs may be RGBA16F, R16F, RGBA8 sRGB or R8. The RHI's
 * linear-colour readback rejects R8 (Vulkan: "Unsupported format [9] for conversion to FLinearColor!") and returns raw sRGB
 * bytes for RGBA8 sRGB, and its float16 readback only takes RGBA16F. These return linear values in every layout:
 * colour maps (sRGB) decoded, coverage maps (R8) replicated into R, G, B and A.
 */
namespace UE::CharacterEditTools::Tattoo::OutputReadback
{
	/** InFloatFlags apply to float maps (as FRenderTarget::ReadLinearColorPixels); 8-bit maps are read raw and decoded. */
	UE_API bool ReadTattooOutputLinear(FTextureRenderTargetResource* InResource, TArray<FLinearColor>& OutPixels, FReadSurfaceDataFlags InFloatFlags = FReadSurfaceDataFlags(RCM_MinMax, CubeFace_MAX));

	UE_API bool ReadTattooOutputFloat16(FTextureRenderTargetResource* InResource, TArray<FFloat16Color>& OutPixels);
}

#undef UE_API
