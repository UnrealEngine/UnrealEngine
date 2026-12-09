// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/DoodleSlateAreaEraseTool.h"
#include "Algo/AllOf.h"
#include "Async/ParallelFor.h"
#include "Containers/BitArray.h"
#include "Containers/Set.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "DoodleView.h"
#include "Geometry/DoodleGeoScene.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Tools/DoodleSlateToolContext.h"
#include "Tools/DoodleSlateToolFunctions.h"

#define LOCTEXT_NAMESPACE "DoodleSlateAreaEraseTool"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Returns whether the triangle with the given corners overlaps the box */
bool IsTriangleOverlappingBox(TConstArrayView<FVector2f> InCorners, const FBox2f& InBox)
{
	if (!FBox2f(InCorners.GetData(), InCorners.Num()).Intersect(InBox))
	{
		return false;
	}

	// A triangle edge separates them when all the box corners are on its outer side
	const FVector2f BoxCorners[4] = { InBox.Min, FVector2f(InBox.Max.X, InBox.Min.Y), InBox.Max, FVector2f(InBox.Min.X, InBox.Max.Y) };
	for (int32 Edge = 0; Edge < 3; ++Edge)
	{
		const FVector2f Start = InCorners[Edge];
		const FVector2f Direction = InCorners[(Edge + 1) % 3] - Start;
		const float InnerSide = FVector2f::CrossProduct(Direction, InCorners[(Edge + 2) % 3] - Start);
		const bool bSeparates = Algo::AllOf(BoxCorners,
			[Start, Direction, InnerSide](const FVector2f& InBoxCorner)
			{
				return FVector2f::CrossProduct(Direction, InBoxCorner - Start) * InnerSide < 0.f;
			});

		if (bSeparates)
		{
			return false;
		}
	}
	return true;
}

/** Adds boxes that cover the triangles with the given corners. Each box overlaps at least one triangle. */
void AddFillBoxes(TArray<FBox2f>& OutBoxes, TConstArrayView<FVector2f> InTriangleCorners, float InMinBoxSize)
{
	const int32 TriangleCount = InTriangleCorners.Num() / 3;
	if (TriangleCount == 0)
	{
		return;
	}

	// The boxes are a grid over the fill's bounds, with at most MaxBoxesAlongAxis boxes along each side
	constexpr int32 MaxBoxesAlongAxis = 16;
	const FBox2f Bounds(InTriangleCorners.GetData(), TriangleCount * 3);
	const FVector2f Extent = Bounds.GetSize();
	const float BoxSize = FMath::Max3(InMinBoxSize, Extent.GetMax() / MaxBoxesAlongAxis, UE_KINDA_SMALL_NUMBER);
	const int32 Columns = FMath::Max(FMath::CeilToInt(Extent.X / BoxSize), 1);
	const int32 Rows = FMath::Max(FMath::CeilToInt(Extent.Y / BoxSize), 1);

	auto GetGridBox = [&Bounds, BoxSize](int32 InColumn, int32 InRow)
		{
			const FVector2f Min = Bounds.Min + FVector2f(static_cast<float>(InColumn), static_cast<float>(InRow)) * BoxSize;
			return FBox2f(Min, Min + FVector2f(BoxSize)).Overlap(Bounds);
		};

	auto GetGridIndex = [BoxSize](float InCoordinate, float InMinCoordinate, int32 InCount)
		{
			return FMath::Clamp(FMath::FloorToInt((InCoordinate - InMinCoordinate) / BoxSize), 0, InCount - 1);
		};

	TBitArray<> IsBoxUsed(false, Columns * Rows);
	for (int32 Triangle = 0; Triangle < TriangleCount; ++Triangle)
	{
		const TConstArrayView<FVector2f> Corners = InTriangleCorners.Slice(Triangle * 3, 3);
		const FBox2f TriangleBounds(Corners.GetData(), Corners.Num());
		const int32 MinColumn = GetGridIndex(TriangleBounds.Min.X, Bounds.Min.X, Columns);
		const int32 MaxColumn = GetGridIndex(TriangleBounds.Max.X, Bounds.Min.X, Columns);
		const int32 MinRow = GetGridIndex(TriangleBounds.Min.Y, Bounds.Min.Y, Rows);
		const int32 MaxRow = GetGridIndex(TriangleBounds.Max.Y, Bounds.Min.Y, Rows);
		for (int32 Row = MinRow; Row <= MaxRow; ++Row)
		{
			for (int32 Column = MinColumn; Column <= MaxColumn; ++Column)
			{
				const int32 BoxIndex = Row * Columns + Column;
				if (!IsBoxUsed[BoxIndex] && IsTriangleOverlappingBox(Corners, GetGridBox(Column, Row)))
				{
					IsBoxUsed[BoxIndex] = true;
				}
			}
		}
	}

	OutBoxes.Reserve(OutBoxes.Num() + IsBoxUsed.CountSetBits());
	for (TConstSetBitIterator<> It(IsBoxUsed); It; ++It)
	{
		OutBoxes.Add(GetGridBox(It.GetIndex() % Columns, It.GetIndex() / Columns));
	}
}

} // namespace
} // Private

FSlateAreaEraseTool::FSlateAreaEraseTool(FSlateTool InShapeTool, const FEraserStyle& InStyle)
	: Style(InStyle)
	, ShapeTool(MoveTemp(InShapeTool))
{
}

void FSlateAreaEraseTool::OnStart(const FSlateToolContext& InContext)
{
	if (!InContext.Point.IsSet())
	{
		return;
	}

	ShapeTool.Start(InContext);
	EraserId = FGuid::NewGuid();
	UpdateEraseMask(InContext);
}

void FSlateAreaEraseTool::OnUpdate(const FSlateToolContext& InContext)
{
	if (!EraserId.IsValid())
	{
		return;
	}

	ShapeTool.Update(InContext);
	UpdateEraseMask(InContext);
}

void FSlateAreaEraseTool::OnCommit(const FSlateToolContext& InContext)
{
	if (!EraserId.IsValid())
	{
		return;
	}

	// The lasso tool adds the points that came after its last update
	ShapeTool.Commit(InContext);
	Erase(InContext);

	// The canvas adds what is left in the preview scene to its scenes after the commit
	ResetPrimitives(InContext.Canvas.GetPreviewScene());
}

void FSlateAreaEraseTool::OnEnd(const FSlateToolContext& InContext)
{
	if (EraserId.IsValid())
	{
		InContext.Canvas.ClearEraseMask();
	}

	ShapeTool.End(InContext);
	EraserId.Invalidate();
}

int32 FSlateAreaEraseTool::OnPaint(const FSlateToolPaintArgs& InArgs) const
{
	constexpr FLinearColor CursorColor(1.f, 1.f, 1.f, 0.6f);
	return PaintBrushCursor(InArgs, Style.Size, CursorColor);
}

EMouseCursor::Type FSlateAreaEraseTool::OnCursorQuery() const
{
	return EMouseCursor::None;
}

void FSlateAreaEraseTool::UpdateEraseMask(const FSlateToolContext& InContext)
{
	FEraseArea Area;
	BuildEraseArea(Area, InContext.Canvas.GetPreviewScene(), InContext.Canvas.GetViewTransform());

	InContext.Canvas.UpdateEraseMaskArea(Area, Style);
}

TArray<FGuid> FSlateAreaEraseTool::HitTestArea(const FSlateToolContext& InContext, const FEraseArea& InArea) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::HitTestEraseArea);

	const FViewTransform ViewTransform = InContext.Canvas.GetViewTransform();
	const ISlateToolContextCanvas& Canvas = InContext.Canvas;

	// A box around a whole fill triangle or a whole brush path segment can reach far past the shape, so both are tested in smaller pieces
	const float PieceSize = FMath::Max(Style.Size, UE_KINDA_SMALL_NUMBER);
	TArray<FBox2f> AreaBoxes(InArea.Boxes);
	Private::AddFillBoxes(AreaBoxes, InArea.TriangleCorners, PieceSize);

	auto GetPieceCount = [PieceSize](FVector2f InStart, FVector2f InEnd)
		{
			return FMath::Max(FMath::CeilToInt(FVector2f::Distance(InStart, InEnd) / PieceSize), 1);
		};

	int32 PieceCount = 0;
	for (const TArray<FVector2f>& BrushPath : InArea.BrushPaths)
	{
		for (int32 PointIndex = 0; PointIndex + 1 < BrushPath.Num(); ++PointIndex)
		{
			PieceCount += GetPieceCount(BrushPath[PointIndex], BrushPath[PointIndex + 1]);
		}
	}

	TArray<FBox2f> LocalBoxes;
	LocalBoxes.Reserve(AreaBoxes.Num() + PieceCount);

	for (const FBox2f& Box : AreaBoxes)
	{
		FBox2f& LocalBox = LocalBoxes.Emplace_GetRef(ForceInit);
		LocalBox += ViewTransform.TransformPoint(Box.Min);
		LocalBox += ViewTransform.TransformPoint(Box.Max);
	}

	// The brush stays round when the view box is stretched, so its radius is added after the transform
	const float BrushRadius = ViewTransform.TransformScalar(Style.Size * 0.5f);
	for (const TArray<FVector2f>& BrushPath : InArea.BrushPaths)
	{
		for (int32 PointIndex = 0; PointIndex + 1 < BrushPath.Num(); ++PointIndex)
		{
			const FVector2f Start = BrushPath[PointIndex];
			const FVector2f End = BrushPath[PointIndex + 1];
			const int32 SegmentPieceCount = GetPieceCount(Start, End);
			for (int32 Piece = 0; Piece < SegmentPieceCount; ++Piece)
			{
				FBox2f LocalBox(ForceInit);
				LocalBox += ViewTransform.TransformPoint(FMath::Lerp(Start, End, static_cast<float>(Piece) / SegmentPieceCount));
				LocalBox += ViewTransform.TransformPoint(FMath::Lerp(Start, End, static_cast<float>(Piece + 1) / SegmentPieceCount));
				LocalBoxes.Add(LocalBox.ExpandBy(BrushRadius));
			}
		}
	}

	TArray<TArray<FGuid>> BoxPrimitives;
	BoxPrimitives.SetNum(LocalBoxes.Num());

	ParallelFor(TEXT("UE::Doodle::HitTestEraseArea"), LocalBoxes.Num(), /*MinBatchSize*/4,
		[&LocalBoxes, &Canvas, &BoxPrimitives](int32 InBoxIndex)
		{
			// Only shown geometry counts. Erasing over what is already erased adds nothing.
			TArray<FGuid>& Primitives = BoxPrimitives[InBoxIndex];
			Canvas.ForEachPrimitiveOverlapping(LocalBoxes[InBoxIndex],
				[&Primitives](const FGuid& InPrimitiveId)
				{
					Primitives.Add(InPrimitiveId);
					return true;
				});
		});

	int32 FoundCount = 0;
	for (const TArray<FGuid>& Primitives : BoxPrimitives)
	{
		FoundCount += Primitives.Num();
	}

	TSet<FGuid> PrimitiveIds;
	PrimitiveIds.Reserve(FoundCount);
	for (const TArray<FGuid>& Primitives : BoxPrimitives)
	{
		PrimitiveIds.Append(Primitives);
	}
	return PrimitiveIds.Array();
}

void FSlateAreaEraseTool::Erase(const FSlateToolContext& InContext)
{
	const FDoodleScene& Shapes = InContext.Canvas.GetPreviewScene();

	FEraseArea Area;
	BuildEraseArea(Area, Shapes, InContext.Canvas.GetViewTransform());

	const TArray<FGuid> PrimitiveIds = HitTestArea(InContext, Area);
	if (PrimitiveIds.IsEmpty())
	{
		return;
	}

	InContext.Canvas.ModifyScenes(LOCTEXT("Erase", "Erase"),
		[this, &PrimitiveIds, &Shapes](FDoodleScene& InScene)
		{
			return EraseShapes(InScene, EraserId, PrimitiveIds, Shapes, Style);
		});
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
