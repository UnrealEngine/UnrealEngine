// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicData/WaterRenderData.h"

#include "CoreMinimal.h"
#include "PixelFormat.h"

namespace WaterAtlasLayout
{
	// Hard floor (world units, 1mm) on any derived texel size: the bootstrap shape texel before the first water mesh reports its geometry density,
	// and the finest normals target when the camera hugs the surface.
	static constexpr float MinTexelSizeFloorWorld = 0.1f;

	bool IsAtlasFormatSupported(EPixelFormat InFormat)
	{
		const EPixelFormatCapabilities RequiredCaps = InFormat == NormalsAtlasFormat ? EPixelFormatCapabilities::TypedUAVStore : EPixelFormatCapabilities::TypedUAVLoad | EPixelFormatCapabilities::TypedUAVStore;
		return UE::PixelFormat::HasCapabilities(InFormat, RequiredCaps);
	}

	int32 GetDisplacementPageResTotal(float MinShapeTexelSize, float LOD0Distance)
	{
		// Texels match the LOD0 geometry quad edge, so size pages such that the LOD0 shape ring
		// (radius = WATER_SHAPE_PAGES_PER_RING_SIDE/2 pages) reaches the distance out to which LOD0 geometry is used.
		// Fall back to a typical usable res when no water mesh has reported yet.
		const int32 UsableTexels = (LOD0Distance > 0.0f && MinShapeTexelSize > 0.0f)
			? FMath::Max(1, FMath::CeilToInt(LOD0Distance / ((WATER_SHAPE_PAGES_PER_RING_SIDE / 2.0f) * MinShapeTexelSize)))
			: 32;
		const int32 PageResRaw = UsableTexels + WATER_SHAPE_PAGE_GUTTER;
		// Displacement generation thread group size is 8x8 so keep multiple of that.
		const int32 PageResUnclamped = FMath::DivideAndRoundUp(PageResRaw, 8) * 8;

		// Clamp to sane limits. Note this res includes a 3 texel gutter for forward-difference normal sampling.
		return FMath::Clamp(PageResUnclamped, 8, 128);
	}

	float GetShapePageExtentLOD0(double ObserverZ, double WaterZ, uint32 PageResTotal, float MinShapeTexelSize, float LOD0Distance, int32 GeometryMaxLOD)
	{
		const float MinPageExtent = GetMinShapePageExtent(PageResTotal, MinShapeTexelSize);

		// Mirror the water mesh's own vertical LOD selection so the atlas coarsens exactly when
		// the mesh finishes morphing to the next LOD, keeping texel size = quad edge * 2^LowestLOD at any altitude.
		const double Height = FMath::Abs(ObserverZ - WaterZ);
		// Fall back to the LOD0 shape ring radius (page res was sized from LOD0Distance, so this is close).
		const float EffectiveLOD0Distance = LOD0Distance > 0.0f ? LOD0Distance : (WATER_SHAPE_PAGES_PER_RING_SIDE / 2.0f) * MinPageExtent;
		// GetLOD0Distance() = GetLODDistance(0, LODScale) = 2 * LODScale, so recover the geometry LOD scale from it.
		const float GeometryLODScale = EffectiveLOD0Distance * 0.5f;

		// The mesh clamps its own LOD selection to its quadtree depth, so the extent ladder stops exactly where the geometry stops coarsening.
		const int32 MaxSteps = GeometryMaxLOD >= 0 ? GeometryMaxLOD : (int32)MaxLODCount;
		const int32 Steps = GeometryLODScale > 0.0f
			? FMath::Clamp(FMath::FloorToInt(FMath::Log2(FMath::Max(FMath::Max((float)Height / GeometryLODScale - 2.0f, 0.0f) * 2.0f, 1.0f))), 0, MaxSteps)
			: 0;

		return MinPageExtent * FMath::Pow(2.0f, (float)Steps);
	}

	// Continuous screen-density target at a given height: one texel spans PixelsPerTexel screen pixels on water at the viewer's distance (rung quantization happens separately, purely for stability).
	static float GetNormalsTargetTexelSizeForHeight(float Height, float ScreenWidth, float TanHalfFovH, float PixelsPerTexel)
	{
		if (PixelsPerTexel <= 0.0f || ScreenWidth <= 0.0f || TanHalfFovH <= 0.0f)
		{
			return 0.0f;
		}

		const float Target = Height * 2.0f * TanHalfFovH * PixelsPerTexel / ScreenWidth;
		return FMath::Max(Target, MinTexelSizeFloorWorld);
	}

	// Rungs per octave of the normals anchor's quantization ladder (absolute, base 1 cm). Quantization
	// exists purely for stability - each frame regenerates normals pages against its own ladder. More rungs track the PixelsPerTexel target
	// tighter (less overshoot) but re-anchor more often as the viewer's height changes.
	static constexpr float NormalsAnchorStepsPerOctave = 2.0f;

	float GetMinShapePageExtent(uint32 PageResTotal, float MinShapeTexelSize)
	{
		// No pow2 rounding so LOD0 texels exactly match the water geometry grid edge length.
		return MinShapeTexelSize * (float)(PageResTotal - WATER_SHAPE_PAGE_GUTTER);
	}

	uint32 ComputeNumActiveShapeLODs(float PageExtentLOD0, float FarDistance, uint32 MaxNumLODs)
	{
		// Even snapping can offset the observer from the grid center by almost two pages.
		const float BaseRadius = (WATER_SHAPE_PAGES_PER_RING_SIDE / 2.0f - 2.0f) * PageExtentLOD0;
		if (BaseRadius <= 0.0f || FarDistance <= BaseRadius)
		{
			return 1u;
		}
		const uint32 N = static_cast<uint32>(FMath::CeilToInt(FMath::Log2(FarDistance / BaseRadius))) + 1u;
		return FMath::Clamp(N, 1u, MaxNumLODs);
	}

	FLadderConfig GetShapeLadderConfig(const FLadderContext& Context)
	{
		FLadderConfig Config;
		Config.AnchorPageExtent = GetShapePageExtentLOD0(Context.ObserverZ, Context.WaterLevelZ, Context.PageResTotal, Context.MinShapeTexelSize, Context.LOD0Distance, Context.GeometryMaxLOD);
		Config.ClipmapRes = WATER_SHAPE_PAGES_PER_RING_SIDE;
		Config.NumRings = ComputeNumActiveShapeLODs(Config.AnchorPageExtent, Context.Settings.FarDistance, MaxLODCount);
		return Config;
	}

	FLadderConfig GetNormalsLadderConfig(const FLadderContext& Context)
	{
		FLadderConfig Config;

		// The toggle turns the whole normals ladder off: no reservation, page culling, generation, or sampling.
		if (!Context.Settings.bNormalsPagesEnabled || Context.MinShapeTexelSize <= 0.0f)
		{
			return Config;
		}

		const float ScreenWidth = Context.ScreenWidth;
		const float TanHalfFovH = Context.TanHalfFovH;
		const float PixelsPerTexel = Context.Settings.NormalsPixelsPerTexel;
		if (PixelsPerTexel <= 0.0f || ScreenWidth <= 0.0f || TanHalfFovH <= 0.0f)
		{
			return Config;
		}

		const float NormalsUsableTexels = (float)(Context.PageResTotal - WATER_NORMALS_PAGE_GUTTER);

		// Density: pages per ring side such that one normals texel spans PixelsPerTexel screen pixels at every ring handoff. Texel size and pixel footprint both grow linearly with distance, so their ratio
		// is constant across the whole frustum - this is THE global quality control, and it responds continuously (quantized to a multiple of 4 for the cull's ring-walk parity math).
		// Screen px per texel at a ring's outer edge = ScreenWidth / (ClipmapRes * Usable * TanHalfFovH).
		const float IdealClipmapRes = ScreenWidth / (PixelsPerTexel * NormalsUsableTexels * FMath::Max(0.01f, TanHalfFovH));
		// Ceil like the original scheme, so the delivered density is never below the request.
		Config.ClipmapRes = (uint32)FMath::Clamp(FMath::DivideAndRoundUp(FMath::CeilToInt(IdealClipmapRes), 4) * 4, 8, (int32)WATER_PAGE_KEY_MAX_GRID_RES);

		// Anchor: the refinement floor near the viewer - the PPT target at the closest visible water (distance ~= height; finer would be subpixel), floored by MinTexelSizeFloorWorld (folded into the target).
		// Quantized DOWN (never coarser than the budget) onto a fixed rung ladder for stability; each frame's table uses that frame's anchor.
		// Deliberately NO relation to the shape ladder and NO disable heuristics: normals pages carry full-band world normals (including content vertex normals cannot represent, e.g. breaking-wave curls),
		// so they exist wherever water is visible; only EnableNormalsPages turns them off.
		const float Height = FMath::Max((float)FMath::Abs(Context.ObserverZ - Context.WaterLevelZ), 1.0f);
		const float TargetTexelSize = GetNormalsTargetTexelSizeForHeight(Height, ScreenWidth, TanHalfFovH, PixelsPerTexel);
		if (TargetTexelSize <= 0.0f)
		{
			return Config;
		}
		const float QuantizedTexel = FMath::Exp2(FMath::Floor(FMath::Log2(TargetTexelSize) * NormalsAnchorStepsPerOctave) / NormalsAnchorStepsPerOctave);
		Config.AnchorPageExtent = QuantizedTexel * NormalsUsableTexels;

		// Allow for the same two-page observer offset as the shape ring count.
		const float BaseRadius = (Config.ClipmapRes / 2.0f - 2.0f) * Config.AnchorPageExtent;
		const float FarDistance = Context.Settings.FarDistance;
		Config.NumRings = (BaseRadius > 0.0f && FarDistance > BaseRadius)
			? FMath::Clamp((uint32)FMath::CeilToInt(FMath::Log2(FarDistance / BaseRadius)) + 1u, 1u, MaxLODCount)
			: 1u;

		return Config;
	}

	FWaterLadderGridAnchors ComputeWaterLadderGridAnchors(const FVector2d& ObserverXY, const FVector3d& PreViewTranslation, const FLadderConfig& Ladder)
	{
		FWaterLadderGridAnchors GridAnchors;
		if (!Ladder.IsEnabled())
		{
			return GridAnchors;
		}

		GridAnchors.NumLODs = Ladder.NumRings;
		GridAnchors.ObserverTranslatedSpace = FVector2f((float)(ObserverXY.X + PreViewTranslation.X), (float)(ObserverXY.Y + PreViewTranslation.Y));

		for (uint32 LodIndex = 0; LodIndex < WATER_MAX_ANCHOR_LODS; ++LodIndex)
		{
			const double PageExtent = (double)Ladder.AnchorPageExtent * (double)(1ull << LodIndex);
			const int64 ObserverTileX = FMath::FloorToInt64(ObserverXY.X / PageExtent);
			const int64 ObserverTileY = FMath::FloorToInt64(ObserverXY.Y / PageExtent);
			checkSlow(FMath::Abs(ObserverTileX) < (1ll << 30) && FMath::Abs(ObserverTileY) < (1ll << 30));

			// Grid center = observer tile snapped down to even.
			GridAnchors.GridCenterWorld[LodIndex] = FVector2d((double)(ObserverTileX & ~1ll) * PageExtent, (double)(ObserverTileY & ~1ll) * PageExtent);
			const double GridCenterX = GridAnchors.GridCenterWorld[LodIndex].X + PreViewTranslation.X;
			const double GridCenterY = GridAnchors.GridCenterWorld[LodIndex].Y + PreViewTranslation.Y;
			GridAnchors.PerLOD[LodIndex] = FVector4f((float)GridCenterX, (float)GridCenterY,
				FMath::AsFloat((uint32)(int32)ObserverTileX), FMath::AsFloat((uint32)(int32)ObserverTileY));
		}

		return GridAnchors;
	}

	uint32 ComputeActivePageCapacity(const FLadderConfig& Ladder, float TanHalfFovH)
	{
		if (!Ladder.IsEnabled())
		{
			return 0u;
		}
		// Ring 0 pages surround the camera and are visible from any direction: horizontal near-surface
		// views still require most of them. Scale only the outer rings by TanHalfFovH - those are
		// distant, their visible fraction narrows proportionally with the frustum.
		const float FovScale = FMath::Max(TanHalfFovH, 0.01f);
		const uint32 PagesRing0 = Ladder.ClipmapRes * Ladder.ClipmapRes;
		const float Pages = PagesRing0 + FovScale * (float)((Ladder.NumRings - 1u) * 3u * PagesRing0 / 4u);
		const uint32 Raw = static_cast<uint32>(AllocateProportion * Pages);
		// Always allocate at least one full row so the atlas is never zero-sized.
		return FMath::Max(WATER_ATLAS_WIDTH_PAGES, (Raw + WATER_ATLAS_WIDTH_PAGES - 1u) / WATER_ATLAS_WIDTH_PAGES * WATER_ATLAS_WIDTH_PAGES);
	}

	uint32 RoundUpToAtlasRows(uint32 PageCount)
	{
		return FMath::Max(WATER_ATLAS_WIDTH_PAGES, (PageCount + WATER_ATLAS_WIDTH_PAGES - 1u) / WATER_ATLAS_WIDTH_PAGES * WATER_ATLAS_WIDTH_PAGES);
	}

	uint32 ComputeActiveHashTableSize(uint32 ActiveAtlasPageCapacity)
	{
		// 2x for a healthy hash table size to minimize collisions.
		return ActiveAtlasPageCapacity * 2u;
	}
}

uint32 FWaterAtlasViewIndices::Add(uint32 ViewKey)
{
	const int32 ExistingIndex = ViewKeys.Find(ViewKey);
	if (ExistingIndex != INDEX_NONE)
	{
		return static_cast<uint32>(ExistingIndex);
	}

	if (ViewKeys.Num() >= WATER_PAGE_KEY_MAX_VIEWS)
	{
		return UINT32_MAX;
	}

	return static_cast<uint32>(ViewKeys.Add(ViewKey));
}

uint32 FWaterAtlasViewIndices::Find(uint32 ViewKey) const
{
	return static_cast<uint32>(ViewKeys.Find(ViewKey));
}

void SetWaterLadderGridAnchorParameters(FWaterLadderGridAnchorParameters& OutParameters, const WaterAtlasLayout::FWaterLadderGridAnchors& InGridAnchors)
{
	for (uint32 LodIndex = 0; LodIndex < WATER_MAX_ANCHOR_LODS; ++LodIndex)
	{
		OutParameters.InLadderGridAnchors[LodIndex] = InGridAnchors.PerLOD[LodIndex];
	}

	OutParameters.InLadderObserverTranslated = FVector4f(InGridAnchors.ObserverTranslatedSpace.X, InGridAnchors.ObserverTranslatedSpace.Y, (float)InGridAnchors.NumLODs, 0.0f);
}
