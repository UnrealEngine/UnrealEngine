// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/DoodleSlateStrokeCapture.h"
#include "Math/UnrealMathUtility.h"
#include "Tools/DoodleSlateToolContext.h"

namespace UE::Doodle
{

bool FSlateStrokeCapture::Start(const FSlateToolContext& InContext, const FSlateStrokeStartParams& InParams)
{
	if (!InContext.Point.IsSet())
	{
		return false;
	}

	PressureCurve = InParams.PressureCurve;
	StrokePressureCurve = InContext.Pressure.IsSet() ? TOptional<ESlatePressureCurve>(InParams.PressureCurve) : TOptional<ESlatePressureCurve>();
	BrushSize = InParams.BrushSize;

	Points.Reset();
	Points.Add(*InContext.Point);
	Pressures.Reset();
	Pressures.Add(InContext.Pressure.Get(1.f));
	return true;
}

int32 FSlateStrokeCapture::AddContextPoints(const FSlateToolContext& InContext)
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
		StrokePressureCurve = PressureCurve;

		const float FirstPressure = bHasIntermediatePressures && !InContext.IntermediatePressures.IsEmpty()
			? InContext.IntermediatePressures[0]
			: *InContext.Pressure;

		for (float& Pressure : Pressures)
		{
			Pressure = FirstPressure;
		}
		AddChangedIndex(0);
	}

	// A context without pressure keeps the last pressure drawn with
	const float FallbackPressure = Pressures.IsEmpty() ? 1.f : Pressures.Last();

	for (int32 PointIndex = 0; PointIndex < InContext.IntermediatePoints.Num(); ++PointIndex)
	{
		const float Pressure = bHasIntermediatePressures ? InContext.IntermediatePressures[PointIndex] : FallbackPressure;
		AddChangedIndex(AddPoint(InContext.IntermediatePoints[PointIndex], Pressure));
	}

	if (InContext.Point.IsSet())
	{
		AddChangedIndex(AddPoint(*InContext.Point, InContext.Pressure.Get(FallbackPressure)));
	}

	return FirstChangedIndex;
}

void FSlateStrokeCapture::Reset()
{
	StrokePressureCurve.Reset();
	Points.Empty();
	Pressures.Empty();
}

float FSlateStrokeCapture::GetStrokeScale(float InPressure) const
{
	return EvaluatePressureCurve(StrokePressureCurve.Get(ESlatePressureCurve::None), InPressure);
}

int32 FSlateStrokeCapture::AddPoint(const FVector2f& InPoint, float InPressure)
{
	if (!Points.IsEmpty())
	{
		// Fraction of the stroke's width a new point must be from the previous for it to be considered.
		constexpr float MinPointDistanceWidthFraction = 0.35f;
		// Minimum point distance in view box space so very thin strokes still filter out sub-pixel jitter
		constexpr float MinPointDistanceFloor = 0.25f;

		const float StrokeWidth = BrushSize * FMath::Max(GetStrokeScale(Pressures.Last()), GetStrokeScale(InPressure));
		const float MinPointDistance = FMath::Max(StrokeWidth * MinPointDistanceWidthFraction, MinPointDistanceFloor);

		// Skip points too close to the last. Only consider pressures greater than the existing
		if (FVector2f::DistSquared(Points.Last(), InPoint) < FMath::Square(MinPointDistance))
		{
			if (!HasPressure() || InPressure <= Pressures.Last())
			{
				return INDEX_NONE;
			}
			Pressures.Last() = InPressure;
			return Pressures.Num() - 1;
		}
	}

	Points.Add(InPoint);
	Pressures.Add(InPressure);
	return Points.Num() - 1;
}

} // UE::Doodle
