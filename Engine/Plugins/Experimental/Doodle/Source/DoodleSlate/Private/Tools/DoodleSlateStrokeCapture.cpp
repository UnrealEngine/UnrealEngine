// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/DoodleSlateStrokeCapture.h"
#include "Math/UnrealMathUtility.h"
#include "Tools/DoodleSlatePressureCurve.h"
#include "Tools/DoodleSlateToolContext.h"

namespace UE::Doodle
{

bool FSlateStrokeCapture::Start(const FSlateToolContext& InContext, const FSlateStrokeStartParams& InParams)
{
	if (!InContext.Point.IsSet())
	{
		return false;
	}

	SizeCurve = InParams.SizeCurve ? *InParams.SizeCurve : FRichCurve();
	OpacityCurve = InParams.OpacityCurve ? *InParams.OpacityCurve : FRichCurve();
	bHasPressure = InContext.Pressure.IsSet();
	BrushSize = InParams.BrushSize;

	Points.Reset();
	Points.Add(*InContext.Point);
	Pressures.Reset();
	Pressures.Add(InContext.Pressure.Get(1.f));
	OpacityPressures.Reset();
	OpacityPressures.Add(InContext.Pressure.Get(1.f));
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
	if (!bHasPressure && InContext.Pressure.IsSet())
	{
		bHasPressure = true;

		const float FirstPressure = bHasIntermediatePressures && !InContext.IntermediatePressures.IsEmpty()
			? InContext.IntermediatePressures[0]
			: *InContext.Pressure;

		for (float& Pressure : Pressures)
		{
			Pressure = FirstPressure;
		}
		for (float& Pressure : OpacityPressures)
		{
			Pressure = FirstPressure;
		}
		AddChangedIndex(0);
	}

	for (int32 PointIndex = 0; PointIndex < InContext.IntermediatePoints.Num(); ++PointIndex)
	{
		const TOptional<float> Pressure = bHasIntermediatePressures
			? TOptional<float>(InContext.IntermediatePressures[PointIndex])
			: TOptional<float>();
		AddChangedIndex(AddPoint(InContext.IntermediatePoints[PointIndex], Pressure));
	}

	if (InContext.Point.IsSet())
	{
		AddChangedIndex(AddPoint(*InContext.Point, InContext.Pressure));
	}

	return FirstChangedIndex;
}

void FSlateStrokeCapture::Reset()
{
	bHasPressure = false;
	Points.Empty();
	Pressures.Empty();
	OpacityPressures.Empty();
}

float FSlateStrokeCapture::GetStrokeScale(float InPressure) const
{
	return bHasPressure ? EvaluatePressureStrokeScale(SizeCurve, InPressure) : 1.f;
}

float FSlateStrokeCapture::GetStrokeOpacity(float InPressure) const
{
	return bHasPressure ? EvaluatePressureStrokeOpacity(OpacityCurve, InPressure) : 1.f;
}

int32 FSlateStrokeCapture::AddPoint(const FVector2f& InPoint, TOptional<float> InPressure)
{
	const float SizePressure = InPressure.Get(Pressures.IsEmpty() ? 1.f : Pressures.Last());
	const float OpacityPressure = InPressure.Get(OpacityPressures.IsEmpty() ? 1.f : OpacityPressures.Last());

	if (!Points.IsEmpty())
	{
		// Fraction of the stroke's width a new point must be from the previous for it to be considered.
		constexpr float MinPointDistanceWidthFraction = 0.35f;
		// Minimum point distance in view box space so very thin strokes still filter out sub-pixel jitter
		constexpr float MinPointDistanceFloor = 0.25f;

		const float StrokeWidth = BrushSize * FMath::Max(GetStrokeScale(Pressures.Last()), GetStrokeScale(SizePressure));
		const float MinPointDistance = FMath::Max(StrokeWidth * MinPointDistanceWidthFraction, MinPointDistanceFloor);

		// Skip points too close to the last. Keep the pressure that draws wider, or the newer one when both draw the same width,
		// because smoothing reads the raw pressures. Opacity keeps its own pressure, since its curve can differ.
		// It keeps the more opaque pressure, or follows the size pressure when both draw at the same opacity.
		if (FVector2f::DistSquared(Points.Last(), InPoint) < FMath::Square(MinPointDistance))
		{
			if (!HasPressure())
			{
				return INDEX_NONE;
			}

			const bool bKeepsSizePressure = SizePressure != Pressures.Last() && GetStrokeScale(SizePressure) >= GetStrokeScale(Pressures.Last());

			const float Opacity = GetStrokeOpacity(OpacityPressure);
			const float LastOpacity = GetStrokeOpacity(OpacityPressures.Last());
			const bool bKeepsOpacityPressure = OpacityPressure != OpacityPressures.Last() && (Opacity > LastOpacity || (Opacity == LastOpacity && bKeepsSizePressure));
			if (bKeepsSizePressure)
			{
				Pressures.Last() = SizePressure;
			}
			if (bKeepsOpacityPressure)
			{
				OpacityPressures.Last() = OpacityPressure;
			}

			return bKeepsSizePressure || bKeepsOpacityPressure
				? Points.Num() - 1
				: INDEX_NONE;
		}
	}

	Points.Add(InPoint);
	Pressures.Add(SizePressure);
	OpacityPressures.Add(OpacityPressure);
	return Points.Num() - 1;
}

} // UE::Doodle
