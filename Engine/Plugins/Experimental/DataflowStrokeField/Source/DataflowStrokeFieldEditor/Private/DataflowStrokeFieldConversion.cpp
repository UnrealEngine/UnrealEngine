// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowStrokeFieldConversion.h"

#include "Dataflow/StrokeField/DataflowStrokeViews.h"
#include "DoodleScene.h"

namespace UE::Dataflow::StrokeField
{
	FCanvasToFieldTransform::FCanvasToFieldTransform(FVector2f InViewBoxSize, float InInsetFraction,
		const FMatrix& InStoredViewProjection, const FMatrix& InLiveViewProjection)
		: ViewBoxSize(InViewBoxSize)
		, InsetFraction(InInsetFraction)
		, StoredViewProjection(InStoredViewProjection)
		, InverseStoredViewProjection(InStoredViewProjection.Inverse())
		, LiveViewProjection(InLiveViewProjection)
		, InverseLiveViewProjection(InLiveViewProjection.Inverse())
	{
		bValid = ViewBoxSize.X > 0.0f && ViewBoxSize.Y > 0.0f && InsetFraction > 0.0f;
		if (!bValid)
		{
			return;
		}

		// Measured over a step either side of the centre rather than differentiated, so the scale comes out of the same reprojection the points themselves go through.
		constexpr float HeightStep = 0.1f;

		float ReprojectionScale = 1.0f;

		FVector2f Above = FVector2f::ZeroVector;
		FVector2f Below = FVector2f::ZeroVector;
		if (ReprojectViewPoint(InverseLiveViewProjection, StoredViewProjection, FVector2f(0.5f, 0.5f - HeightStep), Above)
			&& ReprojectViewPoint(InverseLiveViewProjection, StoredViewProjection, FVector2f(0.5f, 0.5f + HeightStep), Below))
		{
			const float StoredSpan = FMath::Abs(Below.Y - Above.Y);
			if (StoredSpan > UE_SMALL_NUMBER)
			{
				ReprojectionScale = StoredSpan / (2.0f * HeightStep);
			}
		}

		HeightScale = InsetFraction / ViewBoxSize.Y * ReprojectionScale;
	}

	bool FCanvasToFieldTransform::HasSameProjections(const FCanvasToFieldTransform& InOther) const
	{
		return InsetFraction == InOther.InsetFraction
			&& StoredViewProjection == InOther.StoredViewProjection
			&& LiveViewProjection == InOther.LiveViewProjection;
	}

	FVector2f FCanvasToFieldTransform::CanvasToViewport(const FVector2f& InPoint) const
	{
		return FVector2f(InPoint.X / ViewBoxSize.X, InPoint.Y / ViewBoxSize.Y * InsetFraction);
	}

	FVector2f FCanvasToFieldTransform::ViewportToCanvas(const FVector2f& InPoint) const
	{
		return FVector2f(InPoint.X * ViewBoxSize.X, InPoint.Y / InsetFraction * ViewBoxSize.Y);
	}

	FVector2f FCanvasToFieldTransform::TransformPoint(const FVector2f& InPoint) const
	{
		const FVector2f ViewportPoint = CanvasToViewport(InPoint);

		FVector2f FieldPoint = FVector2f::ZeroVector;
		if (!bValid || !ReprojectViewPoint(InverseLiveViewProjection, StoredViewProjection, ViewportPoint, FieldPoint))
		{
			return ViewportPoint;
		}

		return FieldPoint;
	}

	FVector2f FCanvasToFieldTransform::InverseTransformPoint(const FVector2f& InPoint) const
	{
		FVector2f ViewportPoint = InPoint;
		if (bValid)
		{
			ReprojectViewPoint(InverseStoredViewProjection, LiveViewProjection, InPoint, ViewportPoint);
		}

		return ViewportToCanvas(ViewportPoint);
	}

	float FCanvasToFieldTransform::TransformHeight(float InHeight) const
	{
		return InHeight * HeightScale;
	}

	float FCanvasToFieldTransform::InverseTransformHeight(float InHeight) const
	{
		return (HeightScale > UE_SMALL_NUMBER) ? InHeight / HeightScale : InHeight;
	}

	namespace Private
	{
		/**
		* Append every stroke of one primitive kind to the view.
		* InPrimitives is an FDoodleFreeLines or FDoodleLassos, both of which expose TStrokesProvider.
		*/
		template<typename PrimitiveType>
		void AppendStrokes(const PrimitiveType& InPrimitives, bool bClosed, const FCanvasToFieldTransform& InCanvasToField, FDataflowStrokeView& OutView,
			TArray<FGuid>* OutPrimitiveIds)
		{
			const TConstArrayView<float> BrushSizes = InPrimitives.GetBrushSizes();
			const TConstArrayView<FGuid> PrimitiveIds = InPrimitives.GetDescs().GetPrimitiveIds();
			const TConstArrayView<FLinearColor> BrushColors = InPrimitives.GetBrushColors();

			const int32 NumStrokes = InPrimitives.Num();
			for (int32 StrokeIndex = 0; StrokeIndex < NumStrokes; ++StrokeIndex)
			{
				const TConstArrayView<FVector2f> StrokePoints = InPrimitives.GetPoints(StrokeIndex);
				if (StrokePoints.Num() < 2)
				{
					continue;
				}

				FDataflowStroke& Stroke = OutView.Strokes.AddDefaulted_GetRef();
				Stroke.bClosed = bClosed;

				if (OutPrimitiveIds)
				{
					OutPrimitiveIds->Add(PrimitiveIds.IsValidIndex(StrokeIndex) ? PrimitiveIds[StrokeIndex] : FGuid());
				}

				// Brush size is a length in the same space as the points, and a fraction of the view
				// height, so it takes the vertical scale.
				Stroke.BrushSize = BrushSizes.IsValidIndex(StrokeIndex)
					? InCanvasToField.TransformHeight(BrushSizes[StrokeIndex])
					: FDataflowStroke::DefaultBrushSize;

				Stroke.Color = BrushColors.IsValidIndex(StrokeIndex) ? BrushColors[StrokeIndex] : FLinearColor::White;

				// An empty scale range means the stroke was drawn at the brush size throughout.
				const TConstArrayView<float> StrokeScales = InPrimitives.GetStrokeScales(StrokeIndex);
				const bool bHasScales = StrokeScales.Num() == StrokePoints.Num();

				Stroke.Points.Reserve(StrokePoints.Num());
				for (int32 Index = 0; Index < StrokePoints.Num(); ++Index)
				{
					FDataflowStrokePoint& Point = Stroke.Points.AddDefaulted_GetRef();
					Point.Position = InCanvasToField.TransformPoint(StrokePoints[Index]);
					Point.Weight = bHasScales ? StrokeScales[Index] : 1.0f;
				}
			}
		}
	}

	void ConvertSceneToView(const UE::Doodle::FDoodleScene& InScene, const FCanvasToFieldTransform& InCanvasToField, FDataflowStrokeView& OutView,
		TArray<FGuid>* OutPrimitiveIds)
	{
		OutView.Strokes.Reset();
		if (OutPrimitiveIds)
		{
			OutPrimitiveIds->Reset();
		}

		Private::AppendStrokes(InScene.FreeLines, false, InCanvasToField, OutView, OutPrimitiveIds);
		Private::AppendStrokes(InScene.Lassos, true, InCanvasToField, OutView, OutPrimitiveIds);
	}
}
