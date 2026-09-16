// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/DoodleSlateFreeDrawTool.h"
#include "DoodleScene.h"
#include "Geometry/DoodleGeoMisc.h"
#include "Math/UnrealMathUtility.h"
#include "Tools/DoodleSlateTool.h"
#include "Tools/DoodleSlateToolContext.h"
#include "Tools/DoodleSlateToolFunctions.h"

namespace UE::Doodle
{

FSlateFreeDrawTool::FSlateFreeDrawTool(ESlateFreeDrawToolType InType, FSlateFreeDrawToolOptions InOptions)
	: Type(InType)
	, Options(InOptions)
{
}

void FSlateFreeDrawTool::OnStart(const FSlateToolContext& InContext)
{
	if (!InContext.Point.IsSet())
	{
		return;
	}

	FBrushStyle BrushStyle = InContext.Canvas.GetBrushStyle();
	BrushStyle.Color.A = Options.StrokeOpacity;

	FDoodleScene& SceneRef = InContext.Canvas.GetPreviewScene();

	switch (Type)
	{
	case ESlateFreeDrawToolType::Freeform:
		Index = SceneRef.FreeLines.AddFreeLine({
			.Points = { *InContext.Point },
			.BrushStyle = BrushStyle,
			.Desc = InContext.Canvas.CreatePrimitiveDesc(),
		});
		break;

	case ESlateFreeDrawToolType::Lasso:
		Index = SceneRef.Lassos.AddLasso({
			.Points = { *InContext.Point },
			.FillOpacity = Options.FillOpacity,
			.BrushStyle = BrushStyle,
			.Desc = InContext.Canvas.CreatePrimitiveDesc(),
		});
		break;

	default:
		return;
	}

	if (Index == INDEX_NONE)
	{
		return;
	}

	RawPoints.Reset();
	RawPoints.Add(*InContext.Point);

	// The smoothing keeps what it built last update, so a new stroke has to start it from nothing
	for (TArray<FVector2f>& PassOutput : SmoothedPoints)
	{
		PassOutput.Reset();
	}

	// Fraction of the brush size a new point must be from the previous for it to be considered
	constexpr float MinPointDistanceBrushFraction = 0.35f;
	// Minimum point distance in view box space so very thin brushes still filter out sub-pixel jitter
	constexpr float MinPointDistanceFloor = 0.25f;

	MinPointDistSquared = FMath::Square(FMath::Max(BrushStyle.Size * MinPointDistanceBrushFraction, MinPointDistanceFloor));
	SceneRef.MarkDirty();
}

void FSlateFreeDrawTool::OnUpdate(const FSlateToolContext& InContext)
{
	if (!FMath::IsWithin(Index, 0, GetPrimitiveCount(InContext)))
	{
		return;
	}

	// Everything captured so far keeps its value, so only the tail the new points reach has to be re-smoothed
	const int32 OldRawPointCount = RawPoints.Num();

	if (AddContextPoints(InContext))
	{
		RebuildSmoothedPoints(InContext, OldRawPointCount);
	}
}

void FSlateFreeDrawTool::OnCommit(const FSlateToolContext& InContext)
{
	if (!FMath::IsWithin(Index, 0, GetPrimitiveCount(InContext)))
	{
		return;
	}

	// Packets that landed after the last update still belong to the stroke
	const int32 OldRawPointCount = RawPoints.Num();

	if (AddContextPoints(InContext))
	{
		RebuildSmoothedPoints(InContext, OldRawPointCount);
	}
}

void FSlateFreeDrawTool::OnEnd(const FSlateToolContext& InContext)
{
	Index = INDEX_NONE;

	RawPoints.Empty();
	for (TArray<FVector2f>& PassOutput : SmoothedPoints)
	{
		PassOutput.Empty();
	}
}

int32 FSlateFreeDrawTool::OnPaint(const FSlateToolPaintArgs& InArgs) const
{
	return PaintBrushCursor(InArgs);
}

EMouseCursor::Type FSlateFreeDrawTool::OnCursorQuery() const
{
	return EMouseCursor::None;
}

int32 FSlateFreeDrawTool::GetPrimitiveCount(const FSlateToolContext& InContext) const
{
	FDoodleScene& SceneRef = InContext.Canvas.GetPreviewScene();

	switch (Type)
	{
	case ESlateFreeDrawToolType::Freeform:
		return SceneRef.FreeLines.Num();

	case ESlateFreeDrawToolType::Lasso:
		return SceneRef.Lassos.Num();

	default:
		break;
	}
	return 0;
}

bool FSlateFreeDrawTool::AddContextPoints(const FSlateToolContext& InContext)
{
	bool bAddedPoint = false;

	for (const FVector2f& IntermediatePoint : InContext.IntermediatePoints)
	{
		bAddedPoint |= AddRawPoint(IntermediatePoint);
	}

	if (InContext.Point.IsSet())
	{
		bAddedPoint |= AddRawPoint(*InContext.Point);
	}

	return bAddedPoint;
}

bool FSlateFreeDrawTool::AddRawPoint(const FVector2f& InPoint)
{
	// Skip points too close to the last
	if (!RawPoints.IsEmpty() && FVector2f::DistSquared(RawPoints.Last(), InPoint) < MinPointDistSquared)
	{
		return false;
	}

	RawPoints.Add(InPoint);
	return true;
}

void FSlateFreeDrawTool::RebuildSmoothedPoints(const FSlateToolContext& InContext, int32 InOldRawPointCount)
{
	if (!FMath::IsWithin(Index, 0, GetPrimitiveCount(InContext)))
	{
		return;
	}

	SmoothPoints(RawPoints, InOldRawPointCount, SmoothedPoints);
	const TConstArrayView<FVector2f> Result = SmoothedPoints[SmoothIterations - 1];

	FDoodleScene& SceneRef = InContext.Canvas.GetPreviewScene();

	switch (Type)
	{
	case ESlateFreeDrawToolType::Freeform:
		SceneRef.FreeLines.SetPoints(Index, Result);
		break;

	case ESlateFreeDrawToolType::Lasso:
		SceneRef.Lassos.SetPoints(Index, Result);
		break;

	default:
		return;
	}

	SceneRef.MarkDirty();
}

} // UE::Doodle
