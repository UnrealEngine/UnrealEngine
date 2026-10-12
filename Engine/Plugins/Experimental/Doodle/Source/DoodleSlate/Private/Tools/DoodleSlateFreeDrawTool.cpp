// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/DoodleSlateFreeDrawTool.h"
#include "Containers/ArrayView.h"
#include "DoodleScene.h"
#include "Geometry/DoodleGeoSmoothing.h"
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

	StrokePressureCurve = InContext.Pressure.IsSet() ? TOptional<ESlatePressureCurve>(Options.PressureCurve) : TOptional<ESlatePressureCurve>();
	StrokeBrushSize = BrushStyle.Size;

	const float Pressure = InContext.Pressure.Get(1.f);
	const ESlatePressureCurve PressureCurve = StrokePressureCurve.Get(ESlatePressureCurve::None);
	const float StrokeScale = GetStrokeScale(Pressure);
	StrokeTipWidth = StrokeBrushSize * StrokeScale;

	// Without pressure, the stroke stays at the brush size
	TArray<float> StrokeScales;
	if (PressureCurve != ESlatePressureCurve::None)
	{
		StrokeScales.Add(StrokeScale);
	}

	switch (Type)
	{
	case ESlateFreeDrawToolType::Freeform:
		Index = SceneRef.FreeLines.AddFreeLine({
			.Stroke = { .Points = { *InContext.Point }, .Scales = MoveTemp(StrokeScales) },
			.BrushStyle = BrushStyle,
			.Desc = InContext.Canvas.CreatePrimitiveDesc(),
		});
		break;

	case ESlateFreeDrawToolType::Lasso:
		Index = SceneRef.Lassos.AddLasso({
			.Stroke = { .Points = { *InContext.Point }, .Scales = MoveTemp(StrokeScales) },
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
	RawPressures.Reset();
	RawPressures.Add(Pressure);

	// The smoothing keeps what it built last update, so a new stroke has to start it from nothing
	for (TArray<FVector2f>& PassOutput : SmoothedPoints)
	{
		PassOutput.Reset();
	}
	for (TArray<float>& PassOutput : SmoothedPressures)
	{
		PassOutput.Reset();
	}

	SceneRef.MarkDirty();
}

void FSlateFreeDrawTool::OnUpdate(const FSlateToolContext& InContext)
{
	if (!FMath::IsWithin(Index, 0, GetPrimitiveCount(InContext)))
	{
		return;
	}

	// Only the tail from the first changed point needs smoothing again
	const int32 FirstChangedRawPointIndex = AddContextPoints(InContext);
	if (FirstChangedRawPointIndex != INDEX_NONE)
	{
		RebuildSmoothedPoints(InContext, FirstChangedRawPointIndex);
	}
}

void FSlateFreeDrawTool::OnCommit(const FSlateToolContext& InContext)
{
	if (!FMath::IsWithin(Index, 0, GetPrimitiveCount(InContext)))
	{
		return;
	}

	// Late packets still belong to the stroke
	const int32 FirstChangedRawPointIndex = AddContextPoints(InContext);
	if (FirstChangedRawPointIndex != INDEX_NONE)
	{
		RebuildSmoothedPoints(InContext, FirstChangedRawPointIndex);
	}
}

void FSlateFreeDrawTool::OnEnd(const FSlateToolContext& InContext)
{
	Index = INDEX_NONE;
	StrokePressureCurve.Reset();

	RawPoints.Empty();
	RawPressures.Empty();
	SmoothedStrokeScales.Empty();
	for (TArray<FVector2f>& PassOutput : SmoothedPoints)
	{
		PassOutput.Empty();
	}
	for (TArray<float>& PassOutput : SmoothedPressures)
	{
		PassOutput.Empty();
	}
}

int32 FSlateFreeDrawTool::OnPaint(const FSlateToolPaintArgs& InArgs) const
{
	// Only a stroke being drawn shows its pressure width
	return PaintBrushCursor(InArgs, Index != INDEX_NONE ? TOptional<float>(StrokeTipWidth) : TOptional<float>());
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

int32 FSlateFreeDrawTool::AddContextPoints(const FSlateToolContext& InContext)
{
	int32 FirstChangedIndex = INDEX_NONE;
	auto AddChangedIndex = [&FirstChangedIndex](int32 InChangedIndex)
		{
			if (InChangedIndex != INDEX_NONE && (FirstChangedIndex == INDEX_NONE || InChangedIndex < FirstChangedIndex))
			{
				FirstChangedIndex = InChangedIndex;
			}
		};

	const bool bHasIntermediatePressures = InContext.Pressure.IsSet() && InContext.IntermediatePressures.Num() == InContext.IntermediatePoints.Num();

	// Points drawn before the stroke's first reported pressure take that pressure
	if (!StrokePressureCurve.IsSet() && InContext.Pressure.IsSet())
	{
		StrokePressureCurve = Options.PressureCurve;

		const float FirstPressure = bHasIntermediatePressures && !InContext.IntermediatePressures.IsEmpty()
			? InContext.IntermediatePressures[0]
			: *InContext.Pressure;

		for (float& RawPressure : RawPressures)
		{
			RawPressure = FirstPressure;
		}
		AddChangedIndex(0);
	}

	// A context without pressure keeps the last pressure drawn with
	const float FallbackPressure = RawPressures.IsEmpty() ? 1.f : RawPressures.Last();

	for (int32 PointIndex = 0; PointIndex < InContext.IntermediatePoints.Num(); ++PointIndex)
	{
		const float Pressure = bHasIntermediatePressures ? InContext.IntermediatePressures[PointIndex] : FallbackPressure;
		AddChangedIndex(AddRawPoint(InContext.IntermediatePoints[PointIndex], Pressure));
	}

	if (InContext.Point.IsSet())
	{
		AddChangedIndex(AddRawPoint(*InContext.Point, InContext.Pressure.Get(FallbackPressure)));
	}

	return FirstChangedIndex;
}

int32 FSlateFreeDrawTool::AddRawPoint(const FVector2f& InPoint, float InPressure)
{
	if (!RawPoints.IsEmpty())
	{
		// Fraction of the stroke's width a new point must be from the previous for it to be considered.
		constexpr float MinPointDistanceWidthFraction = 0.35f;
		// Minimum point distance in view box space so very thin strokes still filter out sub-pixel jitter
		constexpr float MinPointDistanceFloor = 0.25f;

		const float StrokeWidth = StrokeBrushSize * FMath::Max(GetStrokeScale(RawPressures.Last()), GetStrokeScale(InPressure));
		const float MinPointDistance = FMath::Max(StrokeWidth * MinPointDistanceWidthFraction, MinPointDistanceFloor);

		// Skip points too close to the last. Only consider pressures greater than the existing
		if (FVector2f::DistSquared(RawPoints.Last(), InPoint) < FMath::Square(MinPointDistance))
		{
			if (StrokePressureCurve.Get(ESlatePressureCurve::None) == ESlatePressureCurve::None || InPressure <= RawPressures.Last())
			{
				return INDEX_NONE;
			}
			RawPressures.Last() = InPressure;
			return RawPressures.Num() - 1;
		}
	}

	RawPoints.Add(InPoint);
	RawPressures.Add(InPressure);
	return RawPoints.Num() - 1;
}

void FSlateFreeDrawTool::RebuildSmoothedPoints(const FSlateToolContext& InContext, int32 InUnchangedRawPointCount)
{
	if (!FMath::IsWithin(Index, 0, GetPrimitiveCount(InContext)))
	{
		return;
	}

	SmoothPoints(RawPoints, InUnchangedRawPointCount, SmoothedPoints);
	const TConstArrayView<FVector2f> Result = SmoothedPoints[SmoothIterations - 1];

	// Without pressure or a curve, the stroke stays at the brush size
	const ESlatePressureCurve PressureCurve = StrokePressureCurve.Get(ESlatePressureCurve::None);

	TConstArrayView<float> ResultStrokeScales;
	if (PressureCurve != ESlatePressureCurve::None)
	{
		SmoothPointScalars(RawPressures, InUnchangedRawPointCount, SmoothedPressures);
		SmoothedStrokeScales.Reset();
		for (const float Pressure : SmoothedPressures[SmoothIterations - 1])
		{
			SmoothedStrokeScales.Add(GetStrokeScale(Pressure));
		}
		ResultStrokeScales = SmoothedStrokeScales;
	}

	StrokeTipWidth = StrokeBrushSize * (ResultStrokeScales.IsEmpty() ? 1.f : ResultStrokeScales.Last());

	FDoodleScene& SceneRef = InContext.Canvas.GetPreviewScene();

	switch (Type)
	{
	case ESlateFreeDrawToolType::Freeform:
		SceneRef.FreeLines.SetPoints(Index, Result, ResultStrokeScales);
		break;

	case ESlateFreeDrawToolType::Lasso:
		SceneRef.Lassos.SetPoints(Index, Result, ResultStrokeScales);
		break;

	default:
		return;
	}

	SceneRef.MarkDirty();
}

float FSlateFreeDrawTool::GetStrokeScale(float InPressure) const
{
	return EvaluatePressureCurve(StrokePressureCurve.Get(ESlatePressureCurve::None), InPressure);
}

} // UE::Doodle
