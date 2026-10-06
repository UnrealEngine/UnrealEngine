// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectionVisibilityBufferCache.h"

#include "Containers/ArrayView.h"
#include "Math/IntRect.h"
#include "Math/UnrealMathUtility.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "Selection/DynamicMeshSelectableRegionTestPass.h"

namespace UE::Geometry
{

namespace DynamicMeshSelectionVisibilityBufferCacheLocals
{

[[nodiscard]] static FVector2D ViewportToViewPixelPosition(const FVector2D& InViewportPosition, const FDynamicMeshSelectionPixelSpace& InPixelSpace)
{
	const FVector2D PixelScale = FVector2D(InPixelSpace.ViewRect.Size()) / FVector2D(InPixelSpace.UnscaledViewRect.Size());
	return (InViewportPosition - FVector2D(InPixelSpace.UnscaledViewRect.Min)) * PixelScale;
}

[[nodiscard]] static FIntRect MakeRegionBounds(const FBox2D& InViewportBounds, const FDynamicMeshSelectionPixelSpace& InPixelSpace)
{
	const FVector2D PixelMin = ViewportToViewPixelPosition(InViewportBounds.Min, InPixelSpace);
	const FVector2D PixelMax = ViewportToViewPixelPosition(InViewportBounds.Max, InPixelSpace);

	const FIntPoint ViewSize = InPixelSpace.ViewRect.Size();
	return FIntRect(
		FMath::Clamp(FMath::FloorToInt32(PixelMin.X), 0, ViewSize.X),
		FMath::Clamp(FMath::FloorToInt32(PixelMin.Y), 0, ViewSize.Y),
		FMath::Clamp(FMath::CeilToInt32(PixelMax.X), 0, ViewSize.X),
		FMath::Clamp(FMath::CeilToInt32(PixelMax.Y), 0, ViewSize.Y));
}

[[nodiscard]] static TArray<FVector2f> MakeViewPixelPolygon(
	TConstArrayView<FVector2D> InViewportPolygon, const FDynamicMeshSelectionPixelSpace& InPixelSpace)
{
	TArray<FVector2f> ViewPixelPolygon;
	ViewPixelPolygon.Reserve(InViewportPolygon.Num());
	for (const FVector2D& ViewportPosition : InViewportPolygon)
	{
		ViewPixelPolygon.Add(FVector2f(ViewportToViewPixelPosition(ViewportPosition, InPixelSpace)));
	}
	return ViewPixelPolygon;
}

[[nodiscard]] static bool IsMarqueeRegionValid(const FDynamicMeshSelectionVisibilityBufferCache::FMarqueeQuery& InMarqueeQuery)
{
	return InMarqueeQuery.ViewportBounds.bIsValid
		&& (InMarqueeQuery.ViewportPolygon.IsSet() == false || InMarqueeQuery.ViewportPolygon->Num() >= 3);
}

static void AddMarqueePasses(
	FRDGBuilder& InOutGraphBuilder,
	const FDynamicMeshSelectionVisibilityBufferCache& InVisibilityBufferCache,
	const FDynamicMeshSelectables::FSelectionMode& InMode,
	const FDynamicMeshSelectableModeData::FRenderData& InModeRenderData,
	const FDynamicMeshSelectionVisibilityBufferCache::FMarqueeQuery& InMarqueeQuery,
	FRDGBufferRef OutSelectableInRegionMask)
{
	check(IsInRenderingThread());

	if (!InModeRenderData.AddSelectableRegionTestPassesFunc)
	{
		return;
	}

	const FDynamicMeshSelectionVisibilityBuffer VisibilityBuffer =
		InVisibilityBufferCache.Register_RenderThread(InOutGraphBuilder, InMarqueeQuery.ViewKey, InMode);
	if (VisibilityBuffer.IsValid() == false)
	{
		return;
	}

	FDynamicMeshSelectableRegionTestInputs RegionTestInputs;
	RegionTestInputs.NumSelectables = InModeRenderData.NumSelectables;
	RegionTestInputs.RegionBounds = MakeRegionBounds(InMarqueeQuery.ViewportBounds, VisibilityBuffer.PixelSpace);
	RegionTestInputs.bIncludeOccluded = InMarqueeQuery.bIncludeOccluded;
	if (RegionTestInputs.RegionBounds.Width() <= 0 || RegionTestInputs.RegionBounds.Height() <= 0)
	{
		return;
	}

	if (InMarqueeQuery.ViewportPolygon.IsSet())
	{
		RegionTestInputs.RegionMask = AddDynamicMeshSelectionRegionMaskPass(
			InOutGraphBuilder, RegionTestInputs.RegionBounds, MakeViewPixelPolygon(InMarqueeQuery.ViewportPolygon.GetValue(), VisibilityBuffer.PixelSpace));
	}

	InModeRenderData.AddSelectableRegionTestPassesFunc(InOutGraphBuilder, RegionTestInputs, VisibilityBuffer, OutSelectableInRegionMask);
}

[[nodiscard]] static TRefCountPtr<FRDGPooledBuffer> ConvertToExternalBufferOrNull(FRDGBuilder& InOutGraphBuilder, FRDGBufferRef InBuffer)
{
	return InBuffer != nullptr ? InOutGraphBuilder.ConvertToExternalBuffer(InBuffer) : nullptr;
}

[[nodiscard]] static FRDGBufferRef RegisterExternalBufferOrNull(FRDGBuilder& InOutGraphBuilder, const TRefCountPtr<FRDGPooledBuffer>& InBuffer)
{
	return InBuffer.IsValid() ? InOutGraphBuilder.RegisterExternalBuffer(InBuffer) : nullptr;
}

} // namespace DynamicMeshSelectionVisibilityBufferCacheLocals

using namespace DynamicMeshSelectionVisibilityBufferCacheLocals;

void FDynamicMeshSelectionVisibilityBufferCache::Reset()
{
	check(IsInGameThread());

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectionResetVisibilityBufferCache)(
		[Cache = AsShared()](FRHICommandListImmediate&)
		{
			Cache->VisibilityBufferPerViewKey.Reset();
		});
}

void FDynamicMeshSelectionVisibilityBufferCache::Store_RenderThread(
	FRDGBuilder& InOutGraphBuilder,
	uint32 InViewKey,
	const FDynamicMeshSelectables::FSelectionMode& InMode,
	const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer)
{
	check(IsInRenderingThread());

	if (InViewKey == 0 || InVisibilityBuffer.IsValid() == false)
	{
		return;
	}

	FCachedVisibilityBuffer& Cached = VisibilityBufferPerViewKey.FindOrAdd(InViewKey);
	Cached.Mode = InMode;
	Cached.TriangleIndex = InOutGraphBuilder.ConvertToExternalTexture(InVisibilityBuffer.TriangleIndex);
	Cached.VertexPositionsPerTriangleCorner = InOutGraphBuilder.ConvertToExternalBuffer(InVisibilityBuffer.VertexPositionsPerTriangleCorner);
	Cached.VertexPositionPerPoint = ConvertToExternalBufferOrNull(InOutGraphBuilder, InVisibilityBuffer.VertexPositionPerPoint);
	Cached.VertexPositionPairPerLine = ConvertToExternalBufferOrNull(InOutGraphBuilder, InVisibilityBuffer.VertexPositionPairPerLine);
	Cached.FrontFacingPointMask = ConvertToExternalBufferOrNull(InOutGraphBuilder, InVisibilityBuffer.FrontFacingPointMask);
	Cached.FrontFacingLineMask = ConvertToExternalBufferOrNull(InOutGraphBuilder, InVisibilityBuffer.FrontFacingLineMask);
	Cached.FrontFacingFaceMask = ConvertToExternalBufferOrNull(InOutGraphBuilder, InVisibilityBuffer.FrontFacingFaceMask);
	Cached.LocalToClip = InVisibilityBuffer.LocalToClip;
	Cached.LocalViewOrigin = InVisibilityBuffer.LocalViewOrigin;
	Cached.LocalViewDirection = InVisibilityBuffer.LocalViewDirection;
	Cached.bPerspective = InVisibilityBuffer.bPerspective;
	Cached.bShowBackFaces = InVisibilityBuffer.bShowBackFaces;
	Cached.PixelSpace = InVisibilityBuffer.PixelSpace;
}

FDynamicMeshSelectionVisibilityBuffer FDynamicMeshSelectionVisibilityBufferCache::Register_RenderThread(
	FRDGBuilder& InOutGraphBuilder, uint32 InViewKey, const FDynamicMeshSelectables::FSelectionMode& InMode) const
{
	check(IsInRenderingThread());

	FDynamicMeshSelectionVisibilityBuffer Result;

	const FCachedVisibilityBuffer* Cached = VisibilityBufferPerViewKey.Find(InViewKey);
	if (Cached == nullptr || Cached->Mode != InMode)
	{
		return Result;
	}

	Result.TriangleIndex = InOutGraphBuilder.RegisterExternalTexture(Cached->TriangleIndex);
	Result.VertexPositionsPerTriangleCorner = InOutGraphBuilder.RegisterExternalBuffer(Cached->VertexPositionsPerTriangleCorner);
	Result.VertexPositionPerPoint = RegisterExternalBufferOrNull(InOutGraphBuilder, Cached->VertexPositionPerPoint);
	Result.VertexPositionPairPerLine = RegisterExternalBufferOrNull(InOutGraphBuilder, Cached->VertexPositionPairPerLine);
	Result.FrontFacingPointMask = RegisterExternalBufferOrNull(InOutGraphBuilder, Cached->FrontFacingPointMask);
	Result.FrontFacingLineMask = RegisterExternalBufferOrNull(InOutGraphBuilder, Cached->FrontFacingLineMask);
	Result.FrontFacingFaceMask = RegisterExternalBufferOrNull(InOutGraphBuilder, Cached->FrontFacingFaceMask);
	Result.LocalToClip = Cached->LocalToClip;
	Result.LocalViewOrigin = Cached->LocalViewOrigin;
	Result.LocalViewDirection = Cached->LocalViewDirection;
	Result.bPerspective = Cached->bPerspective;
	Result.bShowBackFaces = Cached->bShowBackFaces;
	Result.PixelSpace = Cached->PixelSpace;
	return Result;
}

TArray<uint64> FDynamicMeshSelectionVisibilityBufferCache::QueryMarquee(
	const FDynamicMeshSelectables::FSelectionMode& InMode,
	const FDynamicMeshSelectableModeData& InModeData,
	const FMarqueeQuery& InMarqueeQuery) const
{
	check(IsInGameThread());
	check(InModeData.SelectionIDPerSelectable.Num() == InModeData.NumSelectables);

	TArray<uint64> EncodedSelectionIDs;

	if (IsMarqueeRegionValid(InMarqueeQuery) == false)
	{
		return EncodedSelectionIDs;
	}

	const FDynamicMeshSelectableBitMaskGPURef SelectableInRegionMask = MakeMarqueeMask(InMode, InModeData, InMarqueeQuery);

	TArray<uint32> Words;
	Words.SetNumZeroed(SelectableInRegionMask->NumWords());

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectionQueryMarquee)(
		[SelectableInRegionMask, &Words](FRHICommandListImmediate& InOutRHICmdList)
		{
			const uint32 NumBytes = (uint32)Words.Num() * sizeof(uint32);
			FRHIGPUBufferReadback Readback(TEXT("DynamicMeshSelection.MarqueeReadback"));
			{
				FRDGBuilder GraphBuilder(InOutRHICmdList);
				AddEnqueueCopyPass(GraphBuilder, &Readback, SelectableInRegionMask->Register_RenderThread(GraphBuilder), NumBytes);
				GraphBuilder.Execute();
			}

			InOutRHICmdList.SubmitAndBlockUntilGPUIdle();
			Readback.Wait(InOutRHICmdList, InOutRHICmdList.GetGPUMask());

			const void* ReadbackData = Readback.Lock(NumBytes);
			FMemory::Memcpy(Words.GetData(), ReadbackData, NumBytes);
			Readback.Unlock();
		});

	FlushRenderingCommands();

	for (int32 WordIndex = 0; WordIndex < Words.Num(); ++WordIndex)
	{
		uint32 Word = Words[WordIndex];
		while (Word != 0u)
		{
			const int32 SelectableIndex = WordIndex * 32 + (int32)FMath::CountTrailingZeros(Word);
			Word &= Word - 1u;
			if (SelectableIndex < InModeData.NumSelectables)
			{
				EncodedSelectionIDs.Add(InModeData.SelectionIDPerSelectable[SelectableIndex].Encoded());
			}
		}
	}

	return EncodedSelectionIDs;
}

FDynamicMeshSelectableBitMaskGPURef FDynamicMeshSelectionVisibilityBufferCache::MakeMarqueeMask(
	const FDynamicMeshSelectables::FSelectionMode& InMode,
	const FDynamicMeshSelectableModeData& InModeData,
	const FMarqueeQuery& InMarqueeQuery) const
{
	check(IsInGameThread());

	FDynamicMeshSelectableBitMaskGPURef Mask = MakeShared<FDynamicMeshSelectableBitMaskGPU, ESPMode::ThreadSafe>(
		FMath::Max(1, FMath::DivideAndRoundUp(InModeData.NumSelectables, 32)));

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectionMakeMarqueeMask)(
		[Cache = AsShared(), Mode = InMode, ModeRenderData = InModeData.RenderData, MarqueeQuery = InMarqueeQuery,
			bRegionValid = IsMarqueeRegionValid(InMarqueeQuery), Mask](FRHICommandListImmediate& InOutRHICmdList)
		{
			FRDGBuilder GraphBuilder(InOutRHICmdList);

			FRDGBufferRef SelectableInRegionMask = Mask->AllocateForFill_RenderThread(GraphBuilder);
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(SelectableInRegionMask), 0u);

			if (bRegionValid)
			{
				AddMarqueePasses(GraphBuilder, *Cache, Mode, *ModeRenderData, MarqueeQuery, SelectableInRegionMask);
			}

			GraphBuilder.Execute();
		});

	return Mask;
}

} // namespace UE::Geometry
