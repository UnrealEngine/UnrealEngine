// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	, Options(MoveTemp(InOptions))
{
}

void FSlateFreeDrawTool::OnStart(const FSlateToolContext& InContext)
{
	if (Type != ESlateFreeDrawToolType::Freeform && Type != ESlateFreeDrawToolType::Lasso)
	{
		return;
	}

	BrushStyle = InContext.Canvas.GetBrushStyle();
	if (Options.BrushSize.IsSet())
	{
		BrushStyle.Size = *Options.BrushSize;
	}
	BrushStyle.Color.A = Options.StrokeOpacity;

	if (!RawStroke.Start(InContext, FSlateStrokeStartParams{ .BrushSize = BrushStyle.Size, .SizeCurve = &Options.PressureSizeCurve, .OpacityCurve = &Options.PressureOpacityCurve }))
	{
		return;
	}

	PrimitiveDesc = InContext.Canvas.CreatePrimitiveDesc();
	bStrokeStarted = true;

	// The smoothing keeps what it built last update, so a new stroke has to start it from nothing
	for (TArray<FVector2f>& PassOutput : SmoothedPoints)
	{
		PassOutput.Reset();
	}
	for (TArray<float>& PassOutput : SmoothedPressures)
	{
		PassOutput.Reset();
	}
	for (TArray<float>& PassOutput : SmoothedOpacityPressures)
	{
		PassOutput.Reset();
	}
	SmoothedStrokeScales.Reset();
	SmoothedStrokeOpacities.Reset();

	RebuildSmoothedPoints(InContext, /*InUnchangedRawPointCount*/0);
}

void FSlateFreeDrawTool::OnUpdate(const FSlateToolContext& InContext)
{
	if (!bStrokeStarted)
	{
		return;
	}

	// Only the tail from the first changed point needs smoothing again
	const int32 FirstChangedRawPointIndex = RawStroke.AddContextPoints(InContext);
	if (FirstChangedRawPointIndex != INDEX_NONE)
	{
		RebuildSmoothedPoints(InContext, FirstChangedRawPointIndex);
	}
}

void FSlateFreeDrawTool::OnCommit(const FSlateToolContext& InContext)
{
	if (!bStrokeStarted)
	{
		return;
	}

	// Late packets still belong to the stroke
	const int32 FirstChangedRawPointIndex = RawStroke.AddContextPoints(InContext);
	if (FirstChangedRawPointIndex != INDEX_NONE)
	{
		RebuildSmoothedPoints(InContext, FirstChangedRawPointIndex);
	}

	// The canvas adds the preview scene to its scenes after the commit
	if (!Options.bDrawInPreviewScene)
	{
		AddStrokeToPreviewScene(InContext);
	}
}

void FSlateFreeDrawTool::OnEnd(const FSlateToolContext& InContext)
{
	if (bStrokeStarted && !Options.bDrawInPreviewScene)
	{
		InContext.Canvas.ClearStrokePreview();
	}
	bStrokeStarted = false;
	PreviewSceneIndex = INDEX_NONE;

	RawStroke.Reset();
	SmoothedStrokeScales.Empty();
	SmoothedStrokeOpacities.Empty();
	for (TArray<FVector2f>& PassOutput : SmoothedPoints)
	{
		PassOutput.Empty();
	}
	for (TArray<float>& PassOutput : SmoothedPressures)
	{
		PassOutput.Empty();
	}
	for (TArray<float>& PassOutput : SmoothedOpacityPressures)
	{
		PassOutput.Empty();
	}
}

int32 FSlateFreeDrawTool::OnPaint(const FSlateToolPaintArgs& InArgs) const
{
	// Only a stroke being drawn shows its pressure width
	return PaintBrushCursor(InArgs, bStrokeStarted ? TOptional<float>(StrokeTipWidth) : TOptional<float>());
}

EMouseCursor::Type FSlateFreeDrawTool::OnCursorQuery() const
{
	return EMouseCursor::None;
}

void FSlateFreeDrawTool::RebuildSmoothedPoints(const FSlateToolContext& InContext, int32 InUnchangedRawPointCount)
{
	int32 FirstChangedPoint = SmoothPoints(RawStroke.GetPoints(), InUnchangedRawPointCount, SmoothedPoints);
	const TConstArrayView<FVector2f> Result = SmoothedPoints[SmoothIterations - 1];

	// Without pressure, the stroke stays at the brush size and opacity
	TConstArrayView<float> ResultStrokeScales;
	TConstArrayView<float> ResultStrokeOpacities;
	if (RawStroke.HasPressure())
	{
		const int32 FirstChangedPressure = SmoothPointScalars(RawStroke.GetPressures(), InUnchangedRawPointCount, SmoothedPressures);
		const int32 FirstChangedOpacityPressure = SmoothPointScalars(RawStroke.GetOpacityPressures(), InUnchangedRawPointCount, SmoothedOpacityPressures);

		// Only the pressures that changed go through the curves again
		const TConstArrayView<float> Pressures = SmoothedPressures[SmoothIterations - 1];
		SmoothedStrokeScales.SetNum(FMath::Min(FirstChangedPressure, SmoothedStrokeScales.Num()));
		SmoothedStrokeScales.Reserve(Pressures.Num());
		for (int32 PointIndex = SmoothedStrokeScales.Num(); PointIndex < Pressures.Num(); ++PointIndex)
		{
			SmoothedStrokeScales.Add(RawStroke.GetStrokeScale(Pressures[PointIndex]));
		}

		const TConstArrayView<float> OpacityPressures = SmoothedOpacityPressures[SmoothIterations - 1];
		SmoothedStrokeOpacities.SetNum(FMath::Min(FirstChangedOpacityPressure, SmoothedStrokeOpacities.Num()));
		SmoothedStrokeOpacities.Reserve(OpacityPressures.Num());
		for (int32 PointIndex = SmoothedStrokeOpacities.Num(); PointIndex < OpacityPressures.Num(); ++PointIndex)
		{
			SmoothedStrokeOpacities.Add(RawStroke.GetStrokeOpacity(OpacityPressures[PointIndex]));
		}

		ResultStrokeScales = SmoothedStrokeScales;
		ResultStrokeOpacities = SmoothedStrokeOpacities;
		FirstChangedPoint = FMath::Min3(FirstChangedPoint, FirstChangedPressure, FirstChangedOpacityPressure);
	}

	StrokeTipWidth = RawStroke.GetBrushSize() * (ResultStrokeScales.IsEmpty() ? 1.f : ResultStrokeScales.Last());

	if (Options.bDrawInPreviewScene)
	{
		UpdateStrokeInPreviewScene(InContext);
		return;
	}

	// Building the stroke's geometry on every change would cost more the longer the stroke gets, so the stroke preview draws it until the commit
	InContext.Canvas.UpdateStrokePreview(FirstChangedPoint, Result, ResultStrokeScales, ResultStrokeOpacities, BrushStyle);
}

int32 FSlateFreeDrawTool::AddStrokeToPreviewScene(const FSlateToolContext& InContext)
{
	const TConstArrayView<FVector2f> Points = SmoothedPoints[SmoothIterations - 1];
	if (Points.IsEmpty())
	{
		return INDEX_NONE;
	}

	// Without pressure, the stroke stays at the brush size and opacity
	TArray<float> StrokeScales;
	TArray<float> StrokeOpacities;
	if (RawStroke.HasPressure())
	{
		StrokeScales = SmoothedStrokeScales;
		StrokeOpacities = SmoothedStrokeOpacities;
	}

	FDoodleScene& SceneRef = InContext.Canvas.GetPreviewScene();

	int32 Index = INDEX_NONE;
	switch (Type)
	{
	case ESlateFreeDrawToolType::Freeform:
		Index = SceneRef.FreeLines.AddFreeLine({
			.Stroke = { .Points = TArray<FVector2f>(Points), .Scales = MoveTemp(StrokeScales), .Opacities = MoveTemp(StrokeOpacities) },
			.BrushStyle = BrushStyle,
			.Desc = PrimitiveDesc,
		});
		break;

	case ESlateFreeDrawToolType::Lasso:
		Index = SceneRef.Lassos.AddLasso({
			.Stroke = { .Points = TArray<FVector2f>(Points), .Scales = MoveTemp(StrokeScales), .Opacities = MoveTemp(StrokeOpacities) },
			.FillOpacity = Options.FillOpacity,
			.BrushStyle = BrushStyle,
			.Desc = PrimitiveDesc,
		});
		break;

	default:
		return INDEX_NONE;
	}

	SceneRef.MarkDirty();
	return Index;
}

void FSlateFreeDrawTool::UpdateStrokeInPreviewScene(const FSlateToolContext& InContext)
{
	if (PreviewSceneIndex == INDEX_NONE)
	{
		PreviewSceneIndex = AddStrokeToPreviewScene(InContext);
		return;
	}

	FDoodleScene& SceneRef = InContext.Canvas.GetPreviewScene();
	const TConstArrayView<FVector2f> Points = SmoothedPoints[SmoothIterations - 1];

	switch (Type)
	{
	case ESlateFreeDrawToolType::Freeform:
		if (!FMath::IsWithin(PreviewSceneIndex, 0, SceneRef.FreeLines.Num()))
		{
			return;
		}
		SceneRef.FreeLines.SetPoints(PreviewSceneIndex, Points, SmoothedStrokeScales, SmoothedStrokeOpacities);
		break;

	case ESlateFreeDrawToolType::Lasso:
		if (!FMath::IsWithin(PreviewSceneIndex, 0, SceneRef.Lassos.Num()))
		{
			return;
		}
		SceneRef.Lassos.SetPoints(PreviewSceneIndex, Points, SmoothedStrokeScales, SmoothedStrokeOpacities);
		break;

	default:
		return;
	}

	SceneRef.MarkDirty();
}

} // UE::Doodle
