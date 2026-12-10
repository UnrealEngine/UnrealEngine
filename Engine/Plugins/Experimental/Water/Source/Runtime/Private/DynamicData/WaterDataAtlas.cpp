// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicData/WaterDataAtlas.h"

#include "DynamicData/WaterDataAtlasStorage.h"
#include "Engine/World.h"
#include "RenderingThread.h"
#include "WaterModule.h"
#include "WaterViewDataDefinitions.h"
#include "RenderGraphUtils.h"
#include "RHI.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "RenderGraphBuilder.h"
#include "GlobalShader.h"
#include "DynamicData/WaterPopulatePagesForPositionsCS.h"

IMPLEMENT_GLOBAL_SHADER(FWaterPopulatePagesForPositionsCS, "/Plugin/Water/Private/DynamicData/WaterPopulatePagesForPositions.usf", "MainCS", SF_Compute);

FWaterDataAtlas::FWaterDataAtlas(const FWaterDataAtlasDesc& InDesc)
	: Desc(InDesc)
	, Storage(MakeShared<FWaterDataAtlasStorage, ESPMode::ThreadSafe>(InDesc))
{
}

void FWaterDataAtlas::UpdateForViews_RenderThread(TConstArrayView<FWaterAtlasViewParams> InViewParams, float InGeometryQuadEdgeLength, float InLOD0Distance, int32 InGeometryMaxLOD, int32 InMaxStackedZones, TWeakObjectPtr<UWorld> InDebugWorld)
{
	check(IsInRenderingThread());
	using namespace WaterAtlasLayout;

	// Empty view params means no observer is registered right now (e.g. during a water-info texture rebuild), not zero demand; keep the current allocation.
	if (!InViewParams.IsEmpty())
	{
		const int32 NumViews = InViewParams.Num();
		float MaxScreenWidth = 0.0f;
		float MaxTanHalfFovH = 0.0f;
		for (const FWaterAtlasViewParams& VP : InViewParams)
		{
			MaxScreenWidth = FMath::Max(MaxScreenWidth, VP.ScreenWidth);
			MaxTanHalfFovH = FMath::Max(MaxTanHalfFovH, VP.TanHalfFovH);
		}

		// Resolve the min shape texel size (override cvar or geometry) and this atlas's page resolution:
		// pinned by the desc, else derived from the water geometry density.
		const float MinShapeTexelSize = GetMinShapeTexelSize(InGeometryQuadEdgeLength);
		const int32 ComputedPageResTotal = Desc.FixedPageResTotal > 0 ? Desc.FixedPageResTotal : GetDisplacementPageResTotal(MinShapeTexelSize, InLOD0Distance);

		// Required ladder reservation = the elementwise most-demanding observer (finest positive anchor, largest ring density/count); height-driven, so it tracks cameras climbing.
		// Page capacity is the SUM over observers: all views share one pool, so per-view demands stack.
		const FWaterAtlasSettings Settings = ReadWaterAtlasSettings();
		FLadderConfig RequiredLadder;
		uint32 SummedPageCapacity = 0;
		for (const FWaterAtlasViewParams& VP : InViewParams)
		{
			FLadderContext Context;
			Context.ObserverZ = VP.ObserverZ;
			Context.WaterLevelZ = VP.WaterLevelZAtView;
			Context.ScreenWidth = VP.ScreenWidth;
			Context.TanHalfFovH = VP.TanHalfFovH;
			Context.PageResTotal = (uint32)ComputedPageResTotal;
			Context.MinShapeTexelSize = MinShapeTexelSize;
			Context.LOD0Distance = InLOD0Distance;
			Context.GeometryMaxLOD = InGeometryMaxLOD;
			Context.Settings = Settings;
			const FLadderConfig ViewLadder = Desc.ComputeLadder(Context);
			RequiredLadder.AnchorPageExtent = (RequiredLadder.AnchorPageExtent > 0.0f && ViewLadder.AnchorPageExtent > 0.0f)
				? FMath::Min(RequiredLadder.AnchorPageExtent, ViewLadder.AnchorPageExtent)
				: FMath::Max(RequiredLadder.AnchorPageExtent, ViewLadder.AnchorPageExtent);
			RequiredLadder.ClipmapRes = FMath::Max(RequiredLadder.ClipmapRes, ViewLadder.ClipmapRes);
			RequiredLadder.NumRings   = FMath::Max(RequiredLadder.NumRings,   ViewLadder.NumRings);
			SummedPageCapacity += ComputeActivePageCapacity(ViewLadder, VP.TanHalfFovH);
		}

		// An atlas whose pages are disabled (e.g. r.Water.Atlas.Normal.Enable off)
		// deallocates entirely; the page-size sentinel re-triggers allocation when it comes back.
		if (!RequiredLadder.IsEnabled())
		{
			if (Storage->GetPageResTotal() != 0)
			{
				Storage->Deinitialize_RenderThread();
				AtlasData_RT.Reset();
				PrevFrameData_RT.Reset();
			}

			LastAtlasParams.Reset();
			LastAllocatedRows = 0;
		}
		else
		{
			const FWaterDataAtlasPageFormat PageFormat = Desc.PageFormat;

			// Expected atlas page row count for the demand. Re-allocate whenever this changes.
			// Floored to the reservation's single-view capacity: any one view's frame ladder may reach the full reservation.
			// Zones stacked in XY each hold their own pages for a shared tile, so each zone stacked beyond the first adds headroom.
			// Zones side by side need none: every tile still belongs to one zone.
			const float ZoneOverlapScale = GetZoneOverlapCapacityScale(InMaxStackedZones);
			const uint32 RequiredPageCapacity = RoundUpToAtlasRows((uint32)FMath::CeilToInt(
				(float)FMath::Max(SummedPageCapacity, ComputeActivePageCapacity(RequiredLadder, MaxTanHalfFovH)) * ZoneOverlapScale));
			const uint32 RequiredRows = RequiredPageCapacity / WATER_ATLAS_WIDTH_PAGES;

			const FWaterDataAtlasParams CurrentParams = ComputeCurrentAtlasParams(MaxScreenWidth, MaxTanHalfFovH, NumViews, MinShapeTexelSize, InLOD0Distance, InGeometryMaxLOD, ZoneOverlapScale);

			// Re-init if the page size or gutter changed, other allocation params changed, the required
			// row count changed, OR the constraining parts of the ladder reservation changed — their page
			// demand may not always move the row count, but the reservation is the per-frame ladder's
			// clamp ceiling. The anchor only constrains when the policy clamps to it; a free anchor
			// (shape) moves with viewer height every frame and must NOT trigger reallocation.
			// The page-size check also catches re-enabling after Deinitialize_RenderThread() (GetPageResTotal() == 0).
			const FLadderConfig AllocatedLadder = Storage->GetAllocationParams_RT().LadderReservation;
			const bool bPageSizeChanged    = (Storage->GetPageResTotal() != (uint32)ComputedPageResTotal) || (Storage->GetAllocationParams_RT().GutterTexels != PageFormat.GutterTexels);
			const bool bOtherParamsChanged = (LastAtlasParams.IsSet() && CurrentParams != *LastAtlasParams);
			const bool bRowCountChanged    = (RequiredRows != LastAllocatedRows);
			const bool bLadderChanged      = RequiredLadder.ClipmapRes != AllocatedLadder.ClipmapRes
				|| RequiredLadder.NumRings != AllocatedLadder.NumRings
				|| (Desc.bClampAnchorToReservation && RequiredLadder.AnchorPageExtent != AllocatedLadder.AnchorPageExtent);
			if (bPageSizeChanged || bOtherParamsChanged || bRowCountChanged || bLadderChanged)
			{
				// Allocation-relevant parameters changed — reallocate the atlas.
				const uint32 OldPageResTotal = Storage->GetPageResTotal();

				FWaterDataAtlasStorage::FAllocationParams AllocParams;
				AllocParams.PageResTotal = (uint32)ComputedPageResTotal;
				AllocParams.GutterTexels = PageFormat.GutterTexels;
				AllocParams.Format = PageFormat.Format;
				AllocParams.MinShapeTexelSize = MinShapeTexelSize;
				AllocParams.LOD0Distance = InLOD0Distance;
				AllocParams.GeometryMaxLOD = InGeometryMaxLOD;
				AllocParams.TanHalfFovH = MaxTanHalfFovH;
				AllocParams.LadderReservation = RequiredLadder;
				AllocParams.PageCapacity = RequiredPageCapacity;
				AllocParams.bDoubleBuffer = Desc.bKeepPrevFrame && AreMotionVectorsEnabled();
				AllocParams.ZoneOverlapScale = ZoneOverlapScale;
				Storage->Initialize_RenderThread(AllocParams);
				AtlasData_RT.Reset();
				PrevFrameData_RT.Reset();
				LastAllocatedRows = RequiredRows;

				UE_LOGF(LogWater, Verbose, "Water %ls atlas (re)initialized: PageResTotal %u to %d (%u usable + %u gutter), ladder Anchor=%.1f cm Res=%u Rings=%u (%u pages, %u rows), MinShapeTexelSize %.2f, LOD0Dist=%.1f, %d observers MaxWidth %.0f MaxTanHalfFovH %.3f.",
					Desc.Label, OldPageResTotal, ComputedPageResTotal,
					(uint32)ComputedPageResTotal - PageFormat.GutterTexels, PageFormat.GutterTexels,
					RequiredLadder.AnchorPageExtent, RequiredLadder.ClipmapRes, RequiredLadder.NumRings,
					RequiredLadder.GetTheoreticalPageCount(), RequiredRows,
					MinShapeTexelSize, InLOD0Distance, NumViews, MaxScreenWidth, MaxTanHalfFovH);
			}
			LastAtlasParams = CurrentParams;
		}
	}

	// Forward the weak world reference to game-thread debug drawing without resolving it here.
	PageDebugWorld = InDebugWorld;
}

void FWaterDataAtlas::BeginFrame_RT(FRDGBuilder& GraphBuilder, const FSceneView& InAnchorView, bool bHasWaterInputs, double InAnchorWaterLevelZ, TConstArrayView<FWaterAtlasViewParams> InViewParams, const WaterAtlasLayout::FWaterAtlasSettings& InSettings)
{
	WaterLevelZ_RT = InAnchorWaterLevelZ;
	PollPageDebugReadback_RT();

	// Double buffer: flip the write set once per render frame, so the other set holds the previous frame.
	// Extra scene renders in the same frame regenerate the current set in place and must not re-flip.
	if (GFrameNumberRenderThread != LastSetFlipFrame_RT)
	{
		LastSetFlipFrame_RT = GFrameNumberRenderThread;
		Storage->FlipSets_RenderThread();

		// The previous frame's set is sampleable only if it was generated against the live GPU resources.
		PrevFrameData_RT.Reset();
		if (Storage->IsDoubleBuffered_RenderThread() && AtlasData_RT.IsSet()
			&& AtlasData_RT->AllocationEpoch == Storage->GetAllocationEpoch_RenderThread()
			&& WaterAtlasLayout::AreMotionVectorsEnabled())
		{
			FWaterDataAtlasPrevFrameData PrevFrameData;
			PrevFrameData.OwnerViewKey = AtlasData_RT->OwnerViewKey;
			PrevFrameData.ViewIndices = AtlasData_RT->ViewIndices;
			ViewData_RT.GenerateKeyArray(PrevFrameData.WriterViewKeys);
			PrevFrameData.Ladder = AtlasData_RT->Ladder;
			PrevFrameData.AtlasPageCapacity = AtlasData_RT->AtlasPageCapacity;
			PrevFrameData.LadderGridAnchors = AtlasData_RT->LadderGridAnchors;
			PrevFrameData.PreViewTranslation = AtlasData_RT->PreViewTranslation;
			PrevFrameData.DeltaSeconds = InAnchorView.Family ? InAnchorView.Family->Time.GetDeltaWorldTimeSeconds() : 0.0f;
			PrevFrameData.AllocationEpoch = AtlasData_RT->AllocationEpoch;
			PrevFrameData_RT = PrevFrameData;
		}
	}

	ViewData_RT.Reset();

	if (!bHasWaterInputs || !WaterAtlasLayout::IsAtlasEnabled() || !Storage->IsAllocated())
	{
		AtlasData_RT.Reset();
		PrevFrameData_RT.Reset();
		return;
	}

	AtlasData_RT = Storage->Init_RenderThread(GraphBuilder, InAnchorView, InAnchorWaterLevelZ, InViewParams, InSettings);

	// A disabled per-frame ladder means no pages can exist this frame — drop the data so downstream
	// stages (culls, generation phase, page lists) skip this atlas entirely.
	if (!AtlasData_RT->Ladder.IsEnabled())
	{
		AtlasData_RT.Reset();
	}
}

const FWaterDataAtlasPrevFrameData* FWaterDataAtlas::GetPrevFrameData_RT() const
{
	// Consumers can run on renders where no flip happened (non-conducting families); the frame and epoch
	// checks reject a snapshot whose set was not flipped this frame or whose GPU resources were replaced.
	const bool bCurrent = PrevFrameData_RT.IsSet()
		&& LastSetFlipFrame_RT == GFrameNumberRenderThread
		&& PrevFrameData_RT->AllocationEpoch == Storage->GetAllocationEpoch_RenderThread();
	return bCurrent ? &PrevFrameData_RT.GetValue() : nullptr;
}

void FWaterDataAtlas::PrepareView_RT(const FSceneView& View, double WaterLevelZ, const WaterAtlasLayout::FWaterAtlasSettings& Settings)
{
	if (!AtlasData_RT.IsSet())
	{
		return;
	}

	FWaterDataAtlasData Data = AtlasData_RT.GetValue();
	Data.OwnerViewKey = View.GetViewKey();
	Data.ViewIndices->Add(Data.OwnerViewKey);
	Data.PreViewTranslation = View.ViewMatrices.GetPreViewTranslation();
	Data.ObserverPositionWorldSpace = -Data.PreViewTranslation;
	const float FovM00 = View.ViewMatrices.GetViewToClip().M[0][0];
	Data.Ladder = Storage->ComputeViewLadder(View.ViewMatrices.GetViewOrigin().Z, WaterLevelZ, (float)View.UnscaledViewRect.Size().X, FovM00 > 0.0f ? 1.0f / FovM00 : 1.0f, Settings);
	Data.LadderGridAnchors = WaterAtlasLayout::ComputeWaterLadderGridAnchors(FVector2D(Data.ObserverPositionWorldSpace), Data.PreViewTranslation, Data.Ladder);

	ViewData_RT.Add(Data.OwnerViewKey, Data);

	if (Data.OwnerViewKey == AtlasData_RT->OwnerViewKey)
	{
		AtlasData_RT = Data;
	}
}

void FWaterDataAtlas::PopulatePagesForView_RT(FRDGBuilder& GraphBuilder, const FSceneView& InView, TConstArrayView<FWaterZoneCullBounds> InZones)
{
	if (const FWaterDataAtlasData* Data = GetViewData_RT(InView.GetViewKey()))
	{
		Storage->PopulatePagesForView_RenderThread(GraphBuilder, *Data, InView, InZones);
	}
}

void FWaterDataAtlas::PopulatePagesForViewDeferred_RT(FRDGBuilder& GraphBuilder, const FWaterDataAtlasData& InShapeAtlasData, const FSceneView& InView, const FWaterZoneStaticInfo& InZoneStaticInfo, const FWaterZoneCullBounds& InZone)
{
	if (const FWaterDataAtlasData* Data = GetViewData_RT(InView.GetViewKey()))
	{
		Storage->PopulatePagesForViewDeferred_RenderThread(GraphBuilder, *Data, InShapeAtlasData, InView, InZoneStaticInfo, InZone);
	}
}

void FWaterDataAtlas::ProcessPageRequestors_RT(FRDGBuilder& GraphBuilder, FWaterInputsCullData& InOutCullData)
{
	if (!AtlasData_RT.IsSet())
	{
		return;
	}

	for (IWaterDataAtlasPageRequestor* Requestor : PageRequestors_RT)
	{
		if (TOptional<IWaterDataAtlasPageRequestor::FPageRequestData> Data = Requestor->GetPageRequestData_RT(GraphBuilder, AtlasData_RT.GetValue()))
		{
			Storage->PopulatePagesForPositions_RenderThread(GraphBuilder, AtlasData_RT.GetValue(), GraphBuilder.CreateSRV(Data->Buffer, PF_A32B32G32R32F), Data->NumPositions);

			if (Data->bCullPositionsValid)
			{
				InOutCullData.RequestPositionsXY.Append(Data->CullPositionsXY);
				// Positions without a zone tag keep inputs of any zone alive.
				for (int32 PositionIndex = 0; PositionIndex < Data->CullPositionsXY.Num(); ++PositionIndex)
				{
					InOutCullData.RequestZoneIndices.Add(Data->CullPositionZones.IsValidIndex(PositionIndex) ? Data->CullPositionZones[PositionIndex] : INDEX_NONE);
				}
			}
			else
			{
				InOutCullData.bEnabled = false;
			}
		}
	}
}

void FWaterDataAtlas::EnqueuePageCountReadback_RT(FRDGBuilder& GraphBuilder)
{
	if (AtlasData_RT.IsSet())
	{
		Storage->EnqueuePageCountReadback_RenderThread(GraphBuilder, AtlasData_RT.GetValue());
	}
}

void FWaterDataAtlas::AddPageRequestor_RT(IWaterDataAtlasPageRequestor* Requestor)
{
	if (Requestor)
	{
		PageRequestors_RT.AddUnique(Requestor);
	}
}

void FWaterDataAtlas::RemovePageRequestor_RT(IWaterDataAtlasPageRequestor* Requestor)
{
	PageRequestors_RT.Remove(Requestor);
}
