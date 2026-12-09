// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DoodleSlateStrokePreview.h"
#include "DoodleSlateCanvasDrawerFunctions.h"
#include "DoodleSlateSceneDrawParams.h"
#include "Math/UnrealMathUtility.h"

namespace UE::Doodle
{

void FSlateStrokePreview::UpdateStroke_RenderThread(int32 InFirstChangedPoint, TConstArrayView<FSlateStrokePreviewPoint> InPoints, const FLinearColor& InColor, float InBrushSize)
{
	Color = InColor;

	// The tile size follows the brush size, so a new brush size leaves the tiles to the next draw
	if (InBrushSize != BrushSize)
	{
		BrushSize = InBrushSize;
		SegmentsByTile.Reset();
		PlacedPixelSize = 0.f;
	}

	// A changed point changes the segment that ends at it too
	const int32 FirstChangedPoint = FMath::Clamp(InFirstChangedPoint, 0, Points.Num());
	const int32 FirstChangedSegment = FMath::Max(FirstChangedPoint - 1, 0);

	// Segments only go into tiles once a draw has given the pixel size
	const bool bTilesPlaced = PlacedPixelSize > 0.f;
	if (bTilesPlaced)
	{
		RemoveSegments(FirstChangedSegment);
	}

	Points.SetNum(FirstChangedPoint);
	Points.Append(InPoints);

	if (bTilesPlaced)
	{
		AddSegments(FirstChangedSegment);
	}
	bDrawTilesCurrent = false;
}

void FSlateStrokePreview::Clear_RenderThread()
{
	Points.Empty();
	SegmentsByTile.Empty();
	DrawTiles.Empty();
	DrawTileSegments.Empty();
	PlacedPixelSize = 0.f;
	bDrawTilesCurrent = false;
}

bool FSlateStrokePreview::HasStroke_RenderThread() const
{
	return !Points.IsEmpty();
}

void FSlateStrokePreview::AddPass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InTargetTexture, const FSlateSceneDrawParams& InDrawParams, float InDisplayGamma)
{
	const float PixelsPerUnit = InDrawParams.GeometryScale * InDrawParams.DPIScale;
	if (Points.IsEmpty() || PixelsPerUnit <= UE_SMALL_NUMBER)
	{
		return;
	}

	// Zooming out past what the tiles hold places the segments again. So does zooming in far, as the tiles are then larger than needed.
	const float PixelSize = 1.f / PixelsPerUnit;
	if (PixelSize > PlacedPixelSize || PixelSize < 0.125f * PlacedPixelSize)
	{
		PlaceTiles(PixelSize);
	}

	if (!bDrawTilesCurrent)
	{
		bDrawTilesCurrent = true;
		DrawTiles.Reset(SegmentsByTile.Num());
		DrawTileSegments.Reset();

		const int32 LastPointIndex = Points.Num() - 1;
		for (const TPair<FIntPoint, TArray<uint32>>& TileSegments : SegmentsByTile)
		{
			float MaxOpacity = 0.f;
			for (const uint32 Segment : TileSegments.Value)
			{
				const int32 StartIndex = static_cast<int32>(Segment);
				MaxOpacity = FMath::Max3(MaxOpacity, Points[StartIndex].Opacity, Points[FMath::Min(StartIndex + 1, LastPointIndex)].Opacity);
			}

			DrawTiles.Add(FSlateStrokePreviewTile
				{
					.Cell = TileSegments.Key,
					.FirstSegment = static_cast<uint32>(DrawTileSegments.Num()),
					.SegmentCount = static_cast<uint32>(TileSegments.Value.Num()),
					.MaxOpacity = MaxOpacity,
				});
			DrawTileSegments.Append(TileSegments.Value);
		}
	}

	AddStrokePreviewPass_RenderThread(InGraphBuilder
		, InTargetTexture
		, FSlateStrokePreviewDraw
		{
			.Points = Points,
			.Tiles = DrawTiles,
			.TileSegments = DrawTileSegments,
			.TileSize = TileSize,
			.Color = Color,
		}
		, InDrawParams
		, InDisplayGamma);
}

int32 FSlateStrokePreview::GetSegmentCount() const
{
	return Points.Num() > 1 ? Points.Num() - 1 : Points.Num();
}

void FSlateStrokePreview::ForEachSegmentTile(int32 InSegment, TFunctionRef<void(const FIntPoint& InTile)> InFunction) const
{
	const FSlateStrokePreviewPoint& Start = Points[InSegment];
	const FSlateStrokePreviewPoint& End = Points[FMath::Min(InSegment + 1, Points.Num() - 1)];

	auto GetTile =
		[TileSize=TileSize](const FVector2f& InPosition)
		{
			return FIntPoint(FMath::FloorToInt32(InPosition.X / TileSize), FMath::FloorToInt32(InPosition.Y / TileSize));
		};

	auto ForEachTileInBox =
		[InFunction, &GetTile](const FVector2f& InMin, const FVector2f& InMax)
		{
			const FIntPoint MinTile = GetTile(InMin);
			const FIntPoint MaxTile = GetTile(InMax);
			for (int32 TileY = MinTile.Y; TileY <= MaxTile.Y; ++TileY)
			{
				for (int32 TileX = MinTile.X; TileX <= MaxTile.X; ++TileX)
				{
					InFunction(FIntPoint(TileX, TileY));
				}
			}
		};

	const FVector2f Reach(FMath::Max(Start.Radius, End.Radius) + TileMargin);
	const FVector2f BoxMin = Start.Position.ComponentMin(End.Position) - Reach;
	const FVector2f BoxMax = Start.Position.ComponentMax(End.Position) + Reach;

	// A long slanted segment would fill most of the tiles of its box. It goes into the tiles along it instead, in steps of half a tile.
	// A step covers half a step more than the reach, so that the steps leave no gap.
	const float StepLength = 0.5f * TileSize;
	const int32 StepCount = FMath::Max(FMath::CeilToInt32(FVector2f::Distance(Start.Position, End.Position) / StepLength), 1);
	const FVector2f StepReach = Reach + FVector2f(0.5f * StepLength);

	// The segment uses its box while the box has no more tiles than the steps would visit
	const int64 StepTileCount = FMath::Square(static_cast<int64>(FMath::CeilToInt32(2.f * StepReach.X / TileSize)) + 1);
	const FIntPoint BoxTileCount = GetTile(BoxMax) - GetTile(BoxMin) + FIntPoint(1, 1);
	if (static_cast<int64>(BoxTileCount.X) * BoxTileCount.Y <= StepTileCount * (static_cast<int64>(StepCount) + 1))
	{
		ForEachTileInBox(BoxMin, BoxMax);
		return;
	}

	for (int32 Step = 0; Step <= StepCount; ++Step)
	{
		const FVector2f Position = FMath::Lerp(Start.Position, End.Position, static_cast<float>(Step) / static_cast<float>(StepCount));
		ForEachTileInBox(Position - StepReach, Position + StepReach);
	}
}

void FSlateStrokePreview::RemoveSegments(int32 InFirstSegment)
{
	if (InFirstSegment <= 0)
	{
		SegmentsByTile.Reset();
		return;
	}

	// Segments go into each tile in order, so the removed ones are at the end of every tile they are in
	const uint32 FirstSegment = static_cast<uint32>(InFirstSegment);
	for (int32 Segment = InFirstSegment; Segment < GetSegmentCount(); ++Segment)
	{
		ForEachSegmentTile(Segment,
			[this, FirstSegment](const FIntPoint& InTile)
			{
				TArray<uint32>* const TileSegments = SegmentsByTile.Find(InTile);
				if (!TileSegments)
				{
					return;
				}

				while (!TileSegments->IsEmpty() && TileSegments->Last() >= FirstSegment)
				{
					TileSegments->Pop(EAllowShrinking::No);
				}

				if (TileSegments->IsEmpty())
				{
					SegmentsByTile.Remove(InTile);
				}
			});
	}
}

void FSlateStrokePreview::PlaceTiles(float InPixelSize)
{
	// The stroke shaders widen each segment's disks by at most this much
	constexpr float StrokeReachMargin = 0.5f;

	// Tiles at least this many pixels wide stay few when the brush is small on screen
	constexpr float MinTilePixelCount = 16.f;

	// A pixel takes the segments within the reach margin of a point up to a pixel away from its center.
	// The tiles leave room to zoom out twice as far.
	PlacedPixelSize = 2.f * InPixelSize;
	TileMargin = StrokeReachMargin + PlacedPixelSize;

	// Tiles about as wide as the brush hold few segments, and each segment goes into few tiles
	TileSize = FMath::Max(BrushSize, MinTilePixelCount * InPixelSize);

	SegmentsByTile.Reset();
	AddSegments(0);
	bDrawTilesCurrent = false;
}

void FSlateStrokePreview::AddSegments(int32 InFirstSegment)
{
	for (int32 Segment = FMath::Max(InFirstSegment, 0); Segment < GetSegmentCount(); ++Segment)
	{
		ForEachSegmentTile(Segment,
			[this, Segment](const FIntPoint& InTile)
			{
				// A segment that is already in the tile is its last one
				TArray<uint32>& TileSegments = SegmentsByTile.FindOrAdd(InTile);
				if (TileSegments.IsEmpty() || TileSegments.Last() != static_cast<uint32>(Segment))
				{
					TileSegments.Add(static_cast<uint32>(Segment));
				}
			});
	}
}

} // UE::Doodle
