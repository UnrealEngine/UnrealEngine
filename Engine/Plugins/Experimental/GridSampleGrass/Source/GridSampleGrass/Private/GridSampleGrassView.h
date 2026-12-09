// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/IndirectArray.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "GridSampleGrassVertexFactory.h"
#include "Math/IntPoint.h"
#include "Math/Plane.h"
#include "Math/Vector.h"
#include "RenderGraphResources.h"
#include "RendererInterface.h"
#include "RenderResource.h"
#include "Templates/UniquePtr.h"

class FSceneView;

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

/** Drawn heights the expansion read last, kept while the window and the section LODs stay put. Render thread only. */
struct FGridSampleGrassHeightCache
{
	TRefCountPtr<IPooledRenderTarget> DrawnHeightsRT;
	TArray<float> DrawnLandscapeLodTable;
	FTextureRHIRef SourceWindow;
	uint32 SourceRevision = 0;
};

/** Grass built for one view: its gridmap window, instances and draw state. Render thread only. */
struct FGridSampleGrassView
{
	FGridSampleGrassGridmapState GridmapState;
	/** Per view, since each view draws the Landscape at its own LODs. */
	FGridSampleGrassHeightCache HeightCache;
	uint64 LastUpdateFrame = MAX_uint64;
	/** Decay time not yet applied to this view's deformation map. */
	float DeformationDeltaAccum = 0.0f;
	float SmoothedDynamicDensityScale = 1.0f;
	float SmoothedViewSpeedCmPerSec = 0.0f;
	FVector LastDynamicDensityViewOrigin = FVector::ZeroVector;
	double LastDynamicDensityTimeSeconds = -1.0;
	/** True while the field is out of this view's reach, so it draws nothing. */
	bool bOutOfReach = false;
	double OutOfReachSinceSeconds = 0.0;

	/** Inputs of the last expansion, compared every frame to decide whether its instances can be drawn again. */
	FVector LastExpandViewOrigin = FVector(TNumericLimits<double>::Max());
	FPlane LastExpandCullPlanes[4] = { FPlane(ForceInit), FPlane(ForceInit), FPlane(ForceInit), FPlane(ForceInit) };
	uint32 LastExpandNumCullPlanes = 0;
	FIntPoint LastExpandOriginCell = FIntPoint::ZeroValue;
	uint32 LastExpandRings = 0;
	int32 LastExpandForceRing = -1;
	int32 LastExpandForceType = -1;
	float LastExpandDensityScale = 1.0f;
	uint32 LastExpandHeightRevision = MAX_uint32;
	FTextureRHIRef LastExpandHeightTexture;
	TArray<float> LastExpandLandscapeLodTable;
	/** Exclusion shapes near the last expanded window, see HashExclusionsNearWindow. */
	uint32 LastExpandExclusionHash = 0;
	uint32 LastExpandChunkRevision = 0;

	/** Same order as the proxy's BinTable, each bakes its bin's buffer offsets into its stream offsets. */
	TIndirectArray<FGridSampleGrassVertexFactory> VertexFactories;
	FShaderResourceViewRHIRef FetchInstanceSRV;
	FBufferRHIRef FetchHullPositionBuffer;
	FBufferRHIRef FetchHullUVBuffer;
	/** Points at this view's pooled instance buffer RHI. */
	FVertexBuffer InstanceBufferWrapper;
	FGridSampleGrassVFUniformBufferRef FrameUniformBuffer;
	/** Persist the compute outputs so mesh batches can reference the RHI buffers. */
	TRefCountPtr<FRDGPooledBuffer> InstancePooled;
	TRefCountPtr<FRDGPooledBuffer> ArgsPooled;

	/** Render resources must be released before they are destroyed. */
	~FGridSampleGrassView();
};

/** Grass views keyed by view state, so every split screen player and viewport gets grass around its own camera. Render thread only. */
class FGridSampleGrassViews
{
public:
	/** Also frees views that stopped drawing. */
	FGridSampleGrassView& FindOrAdd(const FSceneView& View, uint64 FrameNumber);

	/** The view's own grass once built. Views that never build, such as scene captures, draw the first view of the frame. Null while out of reach. */
	const FGridSampleGrassView* FindForDraw(const FSceneView& View) const;

	void Release();

private:
	TMap<uint32, TUniquePtr<FGridSampleGrassView>> Views;
	FGridSampleGrassView* FirstView = nullptr;
	uint64 FirstViewFrame = MAX_uint64;
};
