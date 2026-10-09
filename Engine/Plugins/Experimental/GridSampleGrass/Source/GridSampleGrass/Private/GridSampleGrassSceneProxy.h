// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/IndirectArray.h"
#include "CoreMinimal.h"
#include "PackedNormal.h"
#include "MaterialShared.h"
#include "GridSampleGrassExclusion.h"
#include "GridSampleGrassSettings.h"
#include "Math/Vector2DHalf.h"
#include "Misc/Optional.h"
#include "GridSampleGrassVertexFactory.h"
#include "PrimitiveSceneProxy.h"
#include "RHIFwd.h"
#include "RHIShaderPlatform.h"
#include "RenderGraphFwd.h"
#include "RenderGraphResources.h"

/** Dwords in one DrawIndexedPrimitiveIndirect argument tuple. Mirrored in GridSampleGrassExpand.usf. */
inline constexpr uint32 GridSampleGrassIndirectArgsDwords = 5;

/** One draw bin (geometry: ring x type; impostor: ring x type x azimuth). Mirrored in GridSampleGrassExpand.usf. */
struct FGridSampleGrassBinInfo
{
	uint32 BaseInstance = 0;
	uint32 Capacity = 0;
	uint32 IndexCount = 0;
	uint32 StartIndex = 0;
	uint32 BaseVertex = 0;
	uint32 RingIndex = 0;
	uint32 TypeIndex = 0;
	/** uint32, not bool: this goes into a StructuredBuffer and must match the shader layout. */
	uint32 bIsCard = 0;
};

/** Drawn heights the expansion read last, kept while the window and the section LODs stay put. Render thread only. */
struct FGridSampleGrassHeightCache
{
	TRefCountPtr<IPooledRenderTarget> DrawnHeightsRT;
	TArray<float> DrawnLandscapeLodTable;
	FTextureRHIRef SourceWindow;
	uint32 SourceRevision = 0;
};

namespace GridSampleGrassExpansion
{
	/** Bits of the shader's BinParams.w, so the two dispatch-uniform branches cost no uniform each. */
	inline constexpr uint32 Flag_SplineMask = 1u;
	inline constexpr uint32 Flag_Deformation = 2u;

	struct FConfig
	{
		EShaderPlatform ShaderPlatform = GMaxRHIShaderPlatform;
		FIntPoint GridOriginCell = FIntPoint::ZeroValue;
		int32 GridResolution = 64;
		float CellSizeCm = 60.0f;
		uint32 PlacementSeed = 1337;
		uint32 NumTypes = 1;
		/** Per-ring content code, matching EGridSampleGrassRingContent. */
		FUintVector4 RingContents = FUintVector4(0, 0, 0, 0);
		/** First bin index each ring owns. */
		FUintVector4 RingBinBases = FUintVector4(0, 0, 0, 0);
		/** Outer distance of the last geometry ring, and the card band's near and far starts. */
		float LastGeoRingEndCm = 0.0f;
		float CardBandStartCm = 0.0f;
		float CardBandFarStartCm = 0.0f;
		uint32 NumTotalRings = 2;
		uint32 NumAzimuths = 8;
		/** Debug ring override from r.GridSampleGrass.ForceRing; < 0 keeps the distance rings. */
		int32 ForceRing = -1;
		/** Debug type override from r.GridSampleGrass.ForceType; < 0 keeps the seed layer's types. */
		int32 ForceType = -1;
		/** Per-ring placement thinning; 1 for rings that are not merged. */
		FVector4f RingPassRateScales = FVector4f(1.0f, 1.0f, 1.0f, 1.0f);
		float ImpostorDensityScale = 0.4f;
		/** Slots along one cell axis; the slot count per cell is its square, derived where it is dispatched. */
		uint32 SlotsPerCellAxis = 4;
		/** Signed-distance mask baked from the coverage spline. A hard boundary, not a density scale. */
		FRHITexture* SplineMask = nullptr;
		/** World rect the spline mask covers (the outline's bounds), and the cm its encoding spans. */
		FVector2f SplineMaskCenterCm = FVector2f::ZeroVector;
		FVector2f SplineMaskHalfExtentCm = FVector2f(1.0f, 1.0f);
		float SplineMaskDistanceRangeCm = 1.0f;
		/** Distance inside the outline over which grass fades in, 0 is a hard edge. */
		float CoverageSplineFeatherCm = 0.0f;
		/** False when no interactor is present and the map has decayed, the bend fetch is then skipped. */
		bool bUseDeformationMap = true;
		bool bUseHeight = false;
		TRefCountPtr<IPooledRenderTarget> HeightTexture;
		FVector4f HeightTransform = FVector4f::Zero();
		FVector3f HeightDecode = FVector3f::ZeroVector; // min Z, range Z, ready
		/** Every coarse Landscape LOD and this view's section LODs, set when the height source is a Landscape drawn with LODs. */
		TRefCountPtr<IPooledRenderTarget> LandscapeLodPacked;
		TConstArrayView<float> LandscapeLodTable;
		FGridSampleGrassLandscapeLodPackedLayout LandscapeLodLayout;
		/** Bumped by every new height window, so same-size refills still rebuild the cached heights. */
		uint32 HeightRevision = 0;
		/** Owned by the proxy, required when bUseHeight is set. */
		FGridSampleGrassHeightCache* HeightCache = nullptr;

		/** Artist tuning for ring blending, card density ramps and per-instance variation. */
		FVector4f RingBoundaryJitterCm = FVector4f::One() * GridSampleGrassDefaultBoundaryJitterCm;
		float GeoHandoffStartFraction = 0.7f;
		float GeoHandoffMinPassRate = 0.55f;
		float GeoShrinkFadeCm = 150.0f;
		float CellDensityToScale = 0.2f;
		float CoarseRejectMarginCm = 400.0f;
		float ImpostorNearBoost = 2.2f;
		float ImpostorNearRampCm = 300.0f;
		float ImpostorFarFactor = 0.5f;
		float ImpostorFarRampCm = 400.0f;
		float ImpostorNearScaleBoost = 0.15f;
		float ImpostorFarScaleBoost = 0.55f;
		float ImpostorOuterFadeCm = 450.0f;
		float ImpostorShrinkFadeCm = 300.0f;
		float AzimuthDitherFraction = 0.8f;
		float CardYawJitter = 0.03f;
		FVector4f RingEndsCm = FVector4f(400.0f, 900.0f, 1400.0f, 1800.0f);
		FVector2f ViewPositionCm = FVector2f::ZeroVector;
		/** Camera height above the plane, or absolute world Z when bUseHeight is enabled. */
		float ViewHeightCm = 0.0f;
		FVector2f PlaneCenterCm = FVector2f::ZeroVector;
		FVector2f PlaneHalfExtentCm = FVector2f(1000.0f, 1000.0f);
		float PlaneZCm = 0.0f;
		float DensityScale = 1.0f;
		uint32 NumFrustumPlanes = 0;
		FVector4f FrustumPlanes[4] = { FVector4f::Zero(), FVector4f::Zero(), FVector4f::Zero(), FVector4f::Zero() };
		float MaxBladeRadiusCm = 50.0f;
		TConstArrayView<FGridSampleGrassBinInfo> BinTable;
	};

	struct FOutputs
	{
		FRDGBufferRef InstanceBuffer = nullptr;
		FRDGBufferRef IndirectArgsBuffer = nullptr;
	};

	/** Adds the expand + indirect-args passes. */
	FOutputs AddExpansionPasses(FRDGBuilder& GraphBuilder, FRDGTextureRef SeedTexture, FRDGTextureRef DeformationTexture, FRDGTextureRef CoverageTexture, const FConfig& Config, uint32 TotalInstanceCapacity);
}
struct FGridSampleGrassInteractor;

/** Persistent (cross-frame) gridmap GPU state. Render thread only. */
struct FGridSampleGrassGridmapState
{
	TRefCountPtr<IPooledRenderTarget> SeedRT;
	TRefCountPtr<IPooledRenderTarget> DeformationRT[2];
	/** Index of the deformation texture written last frame. */
	int32 DeformationWriteIndex = 0;
	FIntPoint OriginCell = FIntPoint::ZeroValue;
	bool bResourcesValid = false;
	/** Exclusion coverage pair, allocated when exclusions first reach the window. Cells still in the window copy from the last one. */
	TRefCountPtr<IPooledRenderTarget> CoverageRT[2];
	/** Index of the coverage texture written last. */
	int32 CoverageWriteIndex = 0;
	/** True when the last seed regeneration wrote coverage. */
	bool bCoverageValid = false;
	/** True when the last coverage dropped shapes for the budget, so its cells cannot be reused after a move. */
	bool bCoverageOverBudget = false;
	/** Warn once per field when exclusions exceed the budget, without repeating the warning as the camera or props move. */
	bool bCoverageBudgetWarned = false;

	void Release()
	{
		SeedRT.SafeRelease();
		DeformationRT[0].SafeRelease();
		DeformationRT[1].SafeRelease();
		CoverageRT[0].SafeRelease();
		CoverageRT[1].SafeRelease();
		bResourcesValid = false;
		bCoverageValid = false;
	}
};

namespace GridSampleGrassGridmap
{
	struct FUpdateArgs
	{
		EShaderPlatform ShaderPlatform = GMaxRHIShaderPlatform;
		FIntPoint NewOriginCell = FIntPoint::ZeroValue;
		float CellSizeCm = 60.0f;
		int32 GridResolution = 64;
		uint32 PlacementSeed = 1337;
		float DeltaSeconds = 0.0f;
		float RecoverySeconds = 4.0f;
		/** Bend strength for a stationary interactor plus the per-cm/s speed contribution. */
		float BaseStrength = 0.6f;
		float SpeedStrengthScale = 0.001f;
		/** False skips the deformation decay/stamp pass this frame (bandwidth trim). */
		bool bTickDeformation = true;
		/** True regenerates the seed layer even when the clipmap window has not moved (r.GridSampleGrass.ForceGridmapUpdate). */
		bool bForceSeedRegen = false;
		/** No interactor and decayed, or the CVar is off: the pair is not allocated. */
		bool bDeformationNeutral = false;
		TConstArrayView<float> TypeWeights;
		TConstArrayView<FGridSampleGrassInteractor> Interactors;
		/** Field exclusions, filtered to the current window when rebuilding the seed texture. */
		const GridSampleGrassExclusion::FPackedShapes* Exclusions = nullptr;
	};

	struct FUpdateOutputs
	{
		FRDGTextureRef SeedTexture = nullptr;
		FRDGTextureRef DeformationTexture = nullptr;
		/** False when the deformation pair was never allocated, DeformationTexture is then a placeholder. */
		bool bDeformationValid = false;
		/** True when the decay pass ran, so the caller knows its accumulated delta was applied. */
		bool bConsumedDeltaSeconds = false;
		/** Null when no exclusion reaches the window. */
		FRDGTextureRef CoverageTexture = nullptr;
	};

	/** Adds the seed regen (when the window moved or resources are new) and deformation decay/stamp passes. */
	FUpdateOutputs AddUpdatePasses(FRDGBuilder& GraphBuilder, FGridSampleGrassGridmapState& State, const FUpdateArgs& Args);
}
struct FGridSampleGrassClumpBuffers;

/** Captured atlas plus fitted hull buffers. Render thread only. */
struct FGridSampleGrassImpostorState
{
	TRefCountPtr<IPooledRenderTarget> AtlasRT;
	TRefCountPtr<FRDGPooledBuffer> HullPositionsPooled;
	TRefCountPtr<FRDGPooledBuffer> HullUVsPooled;
	bool bValid = false;

	void Release()
	{
		AtlasRT.SafeRelease();
		HullPositionsPooled.SafeRelease();
		HullUVsPooled.SafeRelease();
		bValid = false;
	}
};

namespace GridSampleGrassImpostor
{
	/** Octagon hull: fixed, the hull-fit shader's groupshared arrays are sized for 8 support directions. */
	constexpr int32 NumHullVertices = 8;

	struct FCaptureArgs
	{
		EShaderPlatform ShaderPlatform = GMaxRHIShaderPlatform;
		/** One clump buffers entry per type (LOD0 meshes). */
		TConstArrayView<const FGridSampleGrassClumpBuffers*> TypeMeshes;
		/** Captured view directions. */
		int32 NumAzimuths = 8;
		/** Atlas tile edge in px. */
		int32 TileSizePx = 128;
		float OpacityMaskClipValue = 1.0f / 3.0f;
		/** Downward pitch of the capture camera in degrees. */
		float CapturePitchDegrees = 8.0f;
		/** Capture volume: half width and full height in cm (shared by all types). */
		FVector2f LocalHalfSizeCm = FVector2f(40.0f, 40.0f);
		/** Clump copies per tile, rotated and receding so a tile reads as a patch instead of one clump. */
		int32 NumCaptureClumps = 4;
		/** Recession of the furthest copy in cm, capped internally so the silhouette stays in the tile. */
		float ClumpSpreadCm = 30.0f;
		/** Multiplies the captured albedo. The capture bakes no lighting, so there is no sun here. */
		FVector3f AlbedoTint = FVector3f(1.0f, 1.0f, 1.0f);
	};

	/** Captures all (type x azimuth) tiles into Atlas (registered by the caller) and fits hulls. Fills State. */
	void AddCapturePasses(FRDGBuilder& GraphBuilder, FGridSampleGrassImpostorState& State, const FCaptureArgs& Args, FRDGTextureRef Atlas);
}

class UGridSampleGrassComponent;
struct FGridSampleGrassHeightWindow;
struct FGridSampleGrassInteractor;

/** Values match r.GridSampleGrass.Debug. */
enum class EGridSampleGrassDebugMode : int32
{
	Off = 0,
	/** Tint by ring content: red clump, yellow merged, blue cards, dimmed with ring index. */
	LodTint = 1,
	/** Bypass the compute frustum cull. */
	DisableCull = 2,
	/** Seed, deformation, impostor atlas, coverage and height overlays at once. */
	AllOverlays = 3,
};

/** Modes that must see a fresh expansion every frame, so static-camera reuse has to stay off. */
inline bool DebugModeForcesExpansion(EGridSampleGrassDebugMode Mode)
{
	return Mode == EGridSampleGrassDebugMode::DisableCull;
}

/** Textures shown by AllOverlays, listed in draw order. */
enum class EGridSampleGrassDebugTexture : int32
{
	Seed,
	Deformation,
	ImpostorAtlas,
	Coverage,
	Height,
};

namespace GridSampleGrassBinSizing
{
	struct FRingDemandArgs
	{
		float RingStartCm = 0.0f;
		float RingEndCm = 0.0f;
		float StartJitterCm = GridSampleGrassDefaultBoundaryJitterCm;
		float EndJitterCm = GridSampleGrassDefaultBoundaryJitterCm;
		/** (SlotsPerCellAxis / CellSizeCm)^2. */
		float SlotsPerCmSqr = 0.0f;
		/** No bin can contain more instances than the entire grid has candidate slots. */
		uint32 MaxCandidateInstances = MAX_uint32;
		/** Card rings: the pass rate peaks at ImpostorDensityScale x NearBoost; every other shader factor only reduces it. */
		float ImpostorDensityScale = 0.4f;
		float NearBoost = 2.2f;
		float AzimuthDitherFraction = 0.8f;
		uint32 NumAzimuths = 8;
	};

	/** Every slot the ring can reach. Merged thinning is a per-slot roll, so sizing deliberately ignores it to stay a hard bound. */
	uint32 GeoBinCapacity(const FRingDemandArgs& Args);

	/** Bound for one card (ring, type, azimuth) bin: the ring at peak card density times the dither-widened wedge share. */
	uint32 CardBinCapacity(const FRingDemandArgs& Args);

	/** Highest chance of a slot producing a card across the density ramps. */
	float CardPassRateMax(const FRingDemandArgs& Args);
}

namespace GridSampleGrassCVars
{
	bool IsEnabled();
	int32 GetQualityAnyThread();
	float GetDensityScale();
	bool IsDeformationEnabled();
	float GetDeformationScale();
	bool IsGridmapUpdateForced();
	float GetDeformationRecoverySecondsOverride();
	int32 GetForceRing();
	int32 GetForceType();
	EGridSampleGrassDebugMode GetDebugMode();
}

struct FGridSampleGrassClumpGeometry
{
	TArray<FVector3f> Positions;
	TArray<FPackedNormal> Normals;
	TArray<FColor> Colors;
	TArray<FVector2DHalf> UVs;
	TArray<uint16> Indices;
};

/** Slot 0 is the capture mesh, then one slot per ring. */
constexpr int32 GridSampleGrassMeshSlotCapture = 0;
constexpr int32 GridSampleGrassMeshSlotFirstRing = 1;
constexpr int32 GridSampleGrassMeshSlotsPerType = GridSampleGrassMeshSlotFirstRing + GridSampleGrassMaxRings;

namespace GridSampleGrassClumpMesh
{
	/** Lod only keys the blade layout, only Merged Clump Lod uses FootprintScale. */
	void Build(const FGridSampleGrassTypeDesc& Type, int32 Lod, float FootprintScale, uint32 Seed, int32 TrianglesPerBlade, int32 BladesPerClump, FGridSampleGrassClumpGeometry& OutGeometry);
}

/** Wrapped in FVertexBuffer/FIndexBuffer so vertex streams can reference them. */
struct FGridSampleGrassClumpBuffers
{
	FVertexBufferWithSRV PositionBuffer;
	FVertexBufferWithSRV NormalBuffer;
	FVertexBufferWithSRV ColorBuffer;
	FVertexBufferWithSRV UVBuffer;
	FIndexBuffer IndexBuffer;
	uint32 NumVertices = 0;
	uint32 NumIndices = 0;

	void Create(FRHICommandListBase& RHICmdList, const TCHAR* DebugName, const FGridSampleGrassClumpGeometry& Geometry, bool bManualVertexFetch = false);
	void Release();
};

/** Persistent GPU state for one grass plane. */
class FGridSampleGrassSceneProxy final : public FPrimitiveSceneProxy
{
public:
	explicit FGridSampleGrassSceneProxy(UGridSampleGrassComponent* Component);
	virtual ~FGridSampleGrassSceneProxy() override;

	//~ Begin FPrimitiveSceneProxy Interface
	virtual SIZE_T GetTypeHash() const override;
	virtual uint32 GetMemoryFootprint() const override;
	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;
	virtual void CreateRenderThreadResources(FRHICommandListBase& RHICmdList) override;
	virtual void DestroyRenderThreadResources() override;
	virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override;
	//~ End FPrimitiveSceneProxy Interface

	/** Each ring owns a slot. */
	int32 GetBinMeshSlot(const FGridSampleGrassBinInfo& Bin) const
	{
		return RingMeshSlots[FMath::Min(Bin.RingIndex, (uint32)GridSampleGrassMaxRings - 1u)];
	}

	void AddComputePasses_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, TConstArrayView<FGridSampleGrassInteractor> Interactors, float DeltaSeconds);
	/** Asks each Landscape section under the packed LOD tiles which LOD it draws for this view. */
	void UpdateLandscapeLodTable(const FSceneView& View, const FIntPoint& WindowTexels);
	/** Called during proxy creation or concurrent end-of-frame dynamic updates. */
	void SetHeightWindow_Concurrent(const FGridSampleGrassHeightWindow& Window, uint32 Revision);
	void SetExclusions_GameThread(const GridSampleGrassExclusion::FPackedShapes& Shapes);

	TRefCountPtr<IPooledRenderTarget> GetDebugTexture(EGridSampleGrassDebugTexture DebugTexture) const;

	/** Game-thread snapshot of everything the render thread needs. */
	struct FConfig
	{
		float CellSizeCm = 60.0f;
		int32 GridResolution = 64;
		uint32 PlacementSeed = 1337;
		FVector4f RingEndsCm = FVector4f(400.0f, 900.0f, 1400.0f, 1800.0f);
		FVector4f RingBoundaryJitterCm = FVector4f::One() * GridSampleGrassDefaultBoundaryJitterCm;
		/** Slots along one cell axis, rounded down from the authored slot count so slots tile the cell evenly. */
		uint32 SlotsPerCellAxis = 4;
		float RecoverySeconds = 4.0f;
		FVector2f PlaneCenterCm = FVector2f::ZeroVector;
		FVector2f PlaneHalfExtentCm = FVector2f(1000.0f, 1000.0f);
		float PlaneZCm = 0.0f;
		uint32 NumTypes = 1;
		uint32 NumAzimuths = 8;
		/** Full artist tuning snapshot. */
		FGridSampleGrassTuning Tuning;
		float ImpostorDensityScale = 0.4f;
		float MaxBladeRadiusCm = 50.0f;
		float MaxBladeHeightCm = 32.0f;
		/** Clump radius plus the reach of a fully leaned blade tip. */
		float MaxClumpExtentCm = 20.0f;
		FVector2f CaptureHalfSizeCm = FVector2f::ZeroVector;
		/** Per-ring content after quality tiers demote it. */
		EGridSampleGrassRingContent RingContents[GridSampleGrassMaxRings] = { EGridSampleGrassRingContent::Clump };
		/** First bin index each ring owns, so the shader needs no per-ring arithmetic. */
		uint32 RingBinBases[GridSampleGrassMaxRings] = { 0 };
		uint32 NumRings = 1;
		/** Outer distance of the last non-card ring; the geometry handoff fade is measured against it. */
		float LastGeoRingEndCm = 0.0f;
		/** Inner and outer distance of the card band, for the near/far card density ramps. */
		float CardBandStartCm = 0.0f;
		float CardBandFarStartCm = 0.0f;
		/** Per-ring placement thinning: 1/FootprintScale^2 for merged rings, 1 otherwise. */
		float RingPassRateScales[GridSampleGrassMaxRings] = { 1.0f, 1.0f, 1.0f, 1.0f };
		/** Per-ring merged footprint, 1 when the ring is not merged. Drives the mesh and the cull margin. */
		float RingFootprintScales[GridSampleGrassMaxRings] = { 1.0f, 1.0f, 1.0f, 1.0f };
		/** Authored per-ring override before defaulting; 0 means inherit the grass type's. */
		float RingMergedFootprintOverrides[GridSampleGrassMaxRings] = { 0.0f, 0.0f, 0.0f, 0.0f };
		/** Triangle budget of the capture mesh. */
		int32 CaptureTrianglesPerBlade = 1;
		/** Per-ring triangle budget. */
		int32 RingTrianglesPerBlade[GridSampleGrassMaxRings] = { 1, 1, 1, 1 };
		/** Per-ring blade count after the unset fallback. 0 for card rings. */
		int32 RingBladesPerClump[GridSampleGrassMaxRings] = { GridSampleGrassBladesPerClumpLod0, GridSampleGrassBladesPerClumpLod0, GridSampleGrassBladesPerClumpLod0, GridSampleGrassBladesPerClumpLod0 };
		bool bAnyCardRing = false;
		/** First card ring, or NumRings when there is none. */
		uint32 FirstCardRing = 1;
		TArray<float, TInlineAllocator<8>> TypeWeights;
		TArray<FGridSampleGrassTypeDesc, TInlineAllocator<8>> Types;
	};

private:
	FConfig Config;
	bool bUseHeight = false;
	FTextureReferenceRHIRef HeightTextureReference;
	FVector4f HeightTransform = FVector4f::Zero();
	FVector3f HeightDecode = FVector3f::ZeroVector;
	uint32 HeightRevision = 0;
	uint32 LastExpandHeightRevision = MAX_uint32;
	/** Packed coarse Landscape LODs from the height feed, null for other height sources. */
	FTextureReferenceRHIRef LandscapeLodPackedTextureReference;
	/** A texture reference only follows a new texture once the RHI thread catches up. The resource's texture covers those frames, or a refill blinks the grass. */
	FTextureRHIRef HeightTextureRHI;
	FTextureRHIRef LandscapeLodPackedTextureRHI;
	FGridSampleGrassLandscapeLodPackedLayout LandscapeLodLayout;
	TRefCountPtr<IPooledRenderTarget> LandscapeLodPackedRT;
	FGridSampleGrassHeightCache HeightCache;
	/** Render system key and render coord of the first tile for each Landscape under the tiles. Found from section positions because LOD groups renumber sections. */
	TArray<TPair<uint32, FIntPoint>, TInlineAllocator<2>> LandscapeLodSystems;
	/** Registered Landscapes and their section counts at the last search, so streaming triggers a new search and a quiet frame does not. */
	TOptional<uint32> LandscapeLodSearchedSignature;
	/** LOD each tile's section draws for this view, and the table the instances were expanded with. */
	TArray<float> LandscapeLodTable;
	TArray<float> LastExpandLandscapeLodTable;
	/** Render-thread copy of the field's exclusion shapes. */
	GridSampleGrassExclusion::FPackedShapes Exclusions;
	/** Exclusion shapes near the last expanded window, see HashExclusionsNearWindow. */
	uint32 LastExpandExclusionHash = 0;
	TRefCountPtr<IPooledRenderTarget> HeightTextureRT;
	/** Mesh slot each ring draws with, unused for card rings. */
	int32 RingMeshSlots[GridSampleGrassMaxRings] = { GridSampleGrassMeshSlotCapture, GridSampleGrassMeshSlotCapture, GridSampleGrassMeshSlotCapture, GridSampleGrassMeshSlotCapture };
	FMaterialRelevance MaterialRelevance;
	const FMaterialRenderProxy* BladeMaterialProxy = nullptr;
	const FMaterialRenderProxy* ImpostorMaterialProxy = nullptr;
	/** Stable across UTexture::UpdateResource, including editor preview-platform switches. */
	FTextureReferenceRHIRef AtlasTextureReference;
	float AtlasOpacityMaskClipValue = 1.0f / 3.0f;
	/** Bound as a texture reference so preview switches resolve the current mask texture. */
	FTextureReferenceRHIRef SplineMaskTextureReference;
	FVector2f SplineMaskCenterCm = FVector2f::ZeroVector;
	FVector2f SplineMaskHalfExtentCm = FVector2f(1.0f, 1.0f);
	float SplineMaskDistanceRangeCm = 1.0f;
	FGridSampleGrassGridmapState GridmapState;
	TArray<FGridSampleGrassBinInfo> BinTable;
	uint32 TotalInstanceCapacity = 0;
	uint64 LastUpdateFrame = MAX_uint64;

	FVector LastExpandViewOrigin = FVector(TNumericLimits<double>::Max());
	FVector LastExpandViewDir = FVector::ZeroVector;
	FIntPoint LastExpandOriginCell = FIntPoint::ZeroValue;
	uint32 LastExpandRings = 0;
	int32 LastExpandForceRing = -1;
	int32 LastExpandForceType = -1;
	float LastExpandDensityScale = 1.0f;
	float SmoothedDynamicDensityScale = 1.0f;
	FVector LastDynamicDensityViewOrigin = FVector::ZeroVector;
	double LastDynamicDensityTimeSeconds = -1.0;
	bool bLoggedMultiViewWarning = false;
	double LastDeformationActivitySeconds = 0.0;
	float DeformationDeltaAccum = 0.0f;
	TArray<FVector2f> LastInteractorPositions;
	/** Atlas tile edge in px, derived from the component's RT (quality-scaled at creation). */
	int32 AtlasTileSizePx = 256;

	void UpdateFrameUniformBuffers(FIntPoint OriginCell, EGridSampleGrassDebugMode DebugMode);
	void UpdateManualFetchBuffers(FRDGBuilder& GraphBuilder);
	float UpdateDynamicDensityScale(const FSceneView& View);

	/** Clump mesh buffers indexed [Type * GridSampleGrassMeshSlotsPerType + mesh slot]. */
	TArray<FGridSampleGrassClumpBuffers> ClumpBuffers;
	/** Same order as BinTable; each bakes its bin's buffer offsets into its stream offsets. */
	TIndirectArray<FGridSampleGrassVertexFactory> VertexFactories;
	FShaderResourceViewRHIRef FetchInstanceSRV;
	FBufferRHIRef FetchHullPositionBuffer;
	FBufferRHIRef FetchHullUVBuffer;
	/** Points at this frame's pooled instance buffer RHI. */
	FVertexBuffer InstanceBufferWrapper;
	FGridSampleGrassVFUniformBufferRef FrameUniformBuffer;

	/** Impostor rendering: captured atlas plus the compute-written hull buffers. */
	FGridSampleGrassImpostorState ImpostorState;
	FVertexBuffer HullPositionsWrapper;
	FVertexBuffer HullUVsWrapper;
	FVertexBuffer ImpostorNormalBuffer;
	FVertexBuffer ImpostorColorBuffer;
	FIndexBuffer ImpostorIndexBuffer;

	/** Persist this frame's compute outputs so mesh batches can reference the RHI buffers. */
	TRefCountPtr<FRDGPooledBuffer> InstancePooled;
	TRefCountPtr<FRDGPooledBuffer> ArgsPooled;
};
