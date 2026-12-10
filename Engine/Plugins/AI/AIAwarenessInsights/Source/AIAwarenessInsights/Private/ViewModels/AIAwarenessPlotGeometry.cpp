// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewModels/AIAwarenessPlotGeometry.h"

#include "Math/UnrealMathUtility.h"

TArray<FVector2D> UE::AIAwarenessInsights::MakeCirclePoints(const FVector2D& Center, double Radius, int32 Segments)
{
	TArray<FVector2D> Points;
	const int32 SafeSegments = FMath::Max(Segments, 3);
	Points.Reserve(SafeSegments + 1);
	for (int32 Index = 0; Index < SafeSegments; ++Index)
	{
		const double Angle = (2.0 * UE_DOUBLE_PI * Index) / SafeSegments;
		Points.Add(Center + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
	}
	const FVector2D FirstPoint = Points[0];
	Points.Add(FirstPoint);
	return Points;
}

void UE::AIAwarenessInsights::ForEachDash(TConstArrayView<FVector2D> Points, int32 DashCount, double DashFraction, TFunctionRef<void(TArray<FVector2D>&&)> Callback)
{
	if (Points.Num() < 2 || DashCount <= 0)
	{
		return;
	}

	// Distance along the polyline at each point.
	TArray<double> Distances;
	Distances.Reserve(Points.Num());
	Distances.Add(0.0);
	for (int32 Index = 1; Index < Points.Num(); ++Index)
	{
		Distances.Add(Distances.Last() + FVector2D::Distance(Points[Index - 1], Points[Index]));
	}
	if (Distances.Last() <= 0.0)
	{
		return;
	}

	const int32 LastSegment = Points.Num() - 2;
	int32 Segment = 0;
	auto PointAt = [&Points, &Distances, LastSegment, &Segment](double Distance)
	{
		while (Segment < LastSegment && Distances[Segment + 1] < Distance)
		{
			++Segment;
		}
		const double SegmentLength = Distances[Segment + 1] - Distances[Segment];
		const double Alpha = SegmentLength > 0.0 ? (Distance - Distances[Segment]) / SegmentLength : 0.0;
		return FMath::Lerp(Points[Segment], Points[Segment + 1], Alpha);
	};

	const double Period = Distances.Last() / DashCount;
	const double DashLength = Period * FMath::Clamp(DashFraction, 0.0, 1.0);
	for (int32 DashIndex = 0; DashIndex < DashCount; ++DashIndex)
	{
		const double DashStart = DashIndex * Period;
		const double DashEnd = DashStart + DashLength;

		TArray<FVector2D> Dash;
		Dash.Add(PointAt(DashStart));
		while (Segment < LastSegment && Distances[Segment + 1] < DashEnd)
		{
			++Segment;
			Dash.Add(Points[Segment]);
		}
		Dash.Add(PointAt(DashEnd));
		Callback(MoveTemp(Dash));
	}
}
