// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VisualizerHandleGuides.h"

#include "PrimitiveDrawInterface.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneManagement.h"
#include "VisualizerHandles.h"

namespace UE::InteractiveVisualizers
{

namespace VisualizerHandleGuidesLocals
{
	// Fractions of the distance the handle sits at, so guides scale with whatever shape they belong to.
	constexpr double DashScale = 0.03;
	constexpr double OvershootScale = 0.25;

	constexpr uint8 DepthPriority = SDPG_Foreground;

	void DrawGuideShape(FPrimitiveDrawInterface&, const FTransform&, const FVisualizerHandleGuideNone&)
	{
	}

	void DrawGuideShape(FPrimitiveDrawInterface& PDI, const FTransform& LocalToWorld, const FVisualizerHandleGuideLine& Line)
	{
		// Sized from where the handle sits rather than the whole run, so the overshoot cannot change dash density.
		const double DashLength = DashScale * FVector::Dist(Line.StartLocal, Line.EndLocal) / (1.0 + OvershootScale);
		if (DashLength <= 0.0)
		{
			return;
		}

		DrawDashedLine(
			&PDI,
			LocalToWorld.TransformPosition(Line.StartLocal),
			LocalToWorld.TransformPosition(Line.EndLocal),
			VisualizerHandleGuideColor,
			DashLength,
			DepthPriority);
	}

	void DrawGuideShape(FPrimitiveDrawInterface& PDI, const FTransform& LocalToWorld, const FVisualizerHandleGuideArc& Arc)
	{
		const double DashLength = DashScale * Arc.Radius;
		if (DashLength <= 0.0)
		{
			return;
		}

		DrawDashedArc(
			PDI,
			LocalToWorld.TransformPosition(Arc.CenterLocal),
			LocalToWorld.TransformVectorNoScale(Arc.AxisULocal),
			LocalToWorld.TransformVectorNoScale(Arc.AxisVLocal),
			Arc.Radius,
			FMath::DegreesToRadians(Arc.MinAngleDegrees),
			FMath::DegreesToRadians(Arc.MaxAngleDegrees),
			VisualizerHandleGuideColor,
			DashLength,
			DepthPriority);
	}
}

FVisualizerHandleGuide MakeVisualizerHandleGuideLine(const FVector& StartLocal, const FVector& HandleLocal)
{
	using namespace VisualizerHandleGuidesLocals;

	const FVisualizerHandleGuideLine Line
	{
		.StartLocal = StartLocal,
		.EndLocal = StartLocal + (1.0 + OvershootScale) * (HandleLocal - StartLocal)
	};

	FVisualizerHandleGuide Guide;
	Guide.Emplace<FVisualizerHandleGuideLine>(Line);

	return Guide;
}

FVisualizerHandleGuide MakeVisualizerHandleGuideArc(
	const FVector& CenterLocal,
	const FVector& AxisULocal,
	const FVector& AxisVLocal,
	double Radius,
	double MinAngleDegrees,
	double MaxAngleDegrees)
{
	const FVisualizerHandleGuideArc Arc
	{
		.CenterLocal = CenterLocal,
		.AxisULocal = AxisULocal,
		.AxisVLocal = AxisVLocal,
		.Radius = Radius,
		.MinAngleDegrees = FMath::Min(MinAngleDegrees, MaxAngleDegrees),
		.MaxAngleDegrees = FMath::Max(MinAngleDegrees, MaxAngleDegrees)
	};

	FVisualizerHandleGuide Guide;
	Guide.Emplace<FVisualizerHandleGuideArc>(Arc);

	return Guide;
}

void DrawVisualizerAngleSector(
	FPrimitiveDrawInterface& PDI,
	const FVector& Apex,
	const FVector& Direction,
	const FVector& PlaneNormal,
	double Radius,
	double HalfAngleDegrees,
	int32 Sections,
	const FColor& Color,
	uint8 DepthPriority)
{
	// The sweep below only holds for perpendicular unit axes, so build them here rather than trust the caller.
	const FVector Normal = PlaneNormal.GetSafeNormal();
	const FVector SweepFromAxis = FVector::VectorPlaneProject(Direction, Normal).GetSafeNormal();
	const FVector TowardsAxis = Normal ^ SweepFromAxis;
	if (Radius <= 0.0 || HalfAngleDegrees <= 0.0 || Normal.IsZero() || SweepFromAxis.IsZero())
	{
		return;
	}

	DrawArc(
		&PDI,
		Apex,
		SweepFromAxis,
		TowardsAxis,
		-HalfAngleDegrees,
		HalfAngleDegrees,
		Radius,
		Sections,
		Color,
		DepthPriority);

	for (const double SweepAngleDegrees : { -HalfAngleDegrees, HalfAngleDegrees })
	{
		const double SweepAngle = FMath::DegreesToRadians(SweepAngleDegrees);
		const FVector SweepDirection = FMath::Cos(SweepAngle) * SweepFromAxis + FMath::Sin(SweepAngle) * TowardsAxis;

		PDI.DrawLine(Apex, Apex + Radius * SweepDirection, Color, DepthPriority);
	}
}

void DrawVisualizerHandleGuide(FPrimitiveDrawInterface& PDI, const FTransform& LocalToWorld, const FVisualizerHandleGuide& Guide)
{
	// An overload per alternative, so a shape added without one fails to compile rather than drawing nothing.
	Visit([&PDI, &LocalToWorld](const auto& Shape) { VisualizerHandleGuidesLocals::DrawGuideShape(PDI, LocalToWorld, Shape); }, Guide);
}

} // namespace UE::InteractiveVisualizers
