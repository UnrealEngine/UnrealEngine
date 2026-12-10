// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VisualizerHandles.h"

#include "HAL/IConsoleManager.h"
#include "PrimitiveDrawInterface.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneView.h"
#include "ToolContextInterfaces.h"
#include "UnrealClient.h"

namespace UE::InteractiveVisualizers
{

namespace VisualizerHandlesLocals
{
	bool bEnableManipulators = true;
	FAutoConsoleVariableRef CVarEnableManipulators(
		TEXT("Editor.ITFVisualizer.EnableManipulators"),
		bEnableManipulators,
		TEXT("If false, ITF visualizers draw no manipulator handles and none can be picked.\n")
	);

	constexpr double HandleSelectedRingScale = 2.0;
	constexpr int32 HandleSelectedRingSides = 24;

	constexpr FColor HandleColor(255, 255, 255);
	constexpr FColor HandleHoveredColor(255, 255, 128);
	constexpr FColor HandleSelectedColor(255, 160, 0);

	/**
	 * Logical pixels are DPI independent, so the display's scale has to be applied before drawing or picking.
	 * Clamped low so a viewport client reporting no DPI scale cannot collapse the handle.
	 */
	double ToDevicePixels(const FViewCameraState& CameraState, double LogicalPixels)
	{
		return LogicalPixels * FMath::Max(1.0, CameraState.DPIScale);
	}

	double GetWorldRadiusForPixelRadius(const FViewCameraState& CameraState, double ViewportWidth, const FVector& WorldPoint, double PixelRadius)
	{
		if (CameraState.bIsOrthographic)
		{
			return CameraState.OrthoWorldCoordinateWidth * PixelRadius / ViewportWidth;
		}

		// Half-angle then scale, not tan of the scaled angle: the latter undershoots by a fifth at 90 degrees.
		const double Distance = FVector::Dist(CameraState.Position, WorldPoint);
		const double HalfFOVRadians = 0.5 * FMath::DegreesToRadians(CameraState.HorizontalFOVDegrees);
		return Distance * (2.0 * PixelRadius / ViewportWidth) * FMath::Tan(HalfFOVRadians);
	}

	/** What a screen-space grab radius needs, gathered once per hit test. */
	struct FGrabMetrics
	{
		FViewCameraState CameraState;
		double ViewportWidth = 1.0;
		double GrabPixelRadius = 0.0;
	};

	TOptional<FGrabMetrics> GetGrabMetrics(const IToolsContextQueriesAPI* QueriesAPI, double HitLogicalRadius)
	{
		if (QueriesAPI == nullptr)
		{
			return {};
		}

		const FViewport* Viewport = QueriesAPI->GetFocusedViewport();
		if (Viewport == nullptr)
		{
			return {};
		}

		FGrabMetrics Metrics;
		QueriesAPI->GetCurrentViewState(Metrics.CameraState);
		Metrics.ViewportWidth = FMath::Max(1, Viewport->GetSizeXY().X);
		Metrics.GrabPixelRadius = ToDevicePixels(Metrics.CameraState, HitLogicalRadius);

		return Metrics;
	}

}

bool AreVisualizerManipulatorsEnabled()
{
	return VisualizerHandlesLocals::bEnableManipulators;
}

FColor GetVisualizerHandleColor(EVisualizerHandleState State)
{
	using namespace VisualizerHandlesLocals;

	switch (State)
	{
	case EVisualizerHandleState::Selected:
		return HandleSelectedColor;

	case EVisualizerHandleState::Hovered:
		return HandleHoveredColor;

	case EVisualizerHandleState::Normal:
		return HandleColor;
	}

	checkNoEntry();
	return HandleColor;
}

FVisualizerHandleStyle GetVisualizerHandleStyle(EVisualizerHandleState State)
{
	FVisualizerHandleStyle Style;
	Style.Color = GetVisualizerHandleColor(State);

	return Style;
}

void DrawVisualizerHandle(
	FPrimitiveDrawInterface& PDI,
	IToolsContextRenderAPI& RenderAPI,
	const FVector& HandleWorld,
	EVisualizerHandleState State,
	const FVisualizerHandleStyle& Style)
{
	using namespace VisualizerHandlesLocals;

	if (State == EVisualizerHandleState::Selected && Style.bDrawSelectionRing)
	{
		DrawVisualizerHandleSelectionRing(PDI, RenderAPI, HandleWorld, Style.Color, Style.LogicalRadius);
	}

	const double DevicePixelDiameter = 2.0 * ToDevicePixels(RenderAPI.GetCameraState(), Style.LogicalRadius);
	PDI.DrawPoint(HandleWorld, Style.Color, static_cast<float>(DevicePixelDiameter), SDPG_Foreground);
}

double GetVisualizerHandleWorldRadius(IToolsContextRenderAPI& RenderAPI, const FVector& HandleWorld, double LogicalRadius)
{
	using namespace VisualizerHandlesLocals;

	// The drawn size is taken from the view rect, not the whole viewport, so a split view scales correctly.
	const FSceneView* SceneView = RenderAPI.GetSceneView();
	if (SceneView == nullptr)
	{
		return 0.0;
	}

	const FViewCameraState CameraState = RenderAPI.GetCameraState();

	return GetWorldRadiusForPixelRadius(CameraState, FMath::Max(1, SceneView->UnscaledViewRect.Width()),
		HandleWorld, ToDevicePixels(CameraState, LogicalRadius));
}

void DrawVisualizerHandleSelectionRing(
	FPrimitiveDrawInterface& PDI,
	IToolsContextRenderAPI& RenderAPI,
	const FVector& HandleWorld,
	const FColor& Color,
	double LogicalRadius)
{
	using namespace VisualizerHandlesLocals;

	const double HandleRadius = GetVisualizerHandleWorldRadius(RenderAPI, HandleWorld, LogicalRadius);
	if (HandleRadius <= 0.0)
	{
		return;
	}

	const FViewCameraState CameraState = RenderAPI.GetCameraState();
	DrawCircle(&PDI, HandleWorld, CameraState.Right(), CameraState.Up(), Color,
		HandleSelectedRingScale * HandleRadius, HandleSelectedRingSides, SDPG_Foreground);
}

void DrawDashedArc(
	FPrimitiveDrawInterface& PDI,
	const FVector& Center,
	const FVector& AxisU,
	const FVector& AxisV,
	double Radius,
	double MinAngle,
	double MaxAngle,
	const FColor& Color,
	double DashLength,
	uint8 DepthPriority)
{
	if (Radius <= 0.0 || DashLength <= 0.0 || MaxAngle <= MinAngle)
	{
		return;
	}

	// Spaced by arc length, so dash density stays even however wide the sweep is.
	const double AngleStep = DashLength / Radius;
	const int32 NumSpans = FMath::Max(1, FMath::CeilToInt((MaxAngle - MinAngle) / AngleStep));

	const auto PointAt = [&Center, &AxisU, &AxisV, Radius](double Angle)
	{
		return Center + Radius * (FMath::Cos(Angle) * AxisU + FMath::Sin(Angle) * AxisV);
	};

	for (int32 SpanIndex = 0; SpanIndex < NumSpans; SpanIndex += 2)
	{
		const double SpanStart = MinAngle + SpanIndex * AngleStep;
		const double SpanEnd = FMath::Min(SpanStart + AngleStep, MaxAngle);
		PDI.DrawLine(PointAt(SpanStart), PointAt(SpanEnd), Color, DepthPriority);
	}
}

FInputRayHit HitTestVisualizerHandleSegment(
	const FInputDeviceRay& Ray,
	const IToolsContextQueriesAPI* QueriesAPI,
	const FVector& StartWorld,
	const FVector& EndWorld,
	double HitLogicalRadius)
{
	using namespace VisualizerHandlesLocals;

	const FVector SegmentDelta = EndWorld - StartWorld;
	const double SegmentLengthSquared = SegmentDelta.SizeSquared();
	if (SegmentLengthSquared <= UE_DOUBLE_SMALL_NUMBER)
	{
		return HitTestVisualizerHandleSphere(Ray, QueriesAPI, StartWorld, HitLogicalRadius);
	}

	const TOptional<FGrabMetrics> Metrics = GetGrabMetrics(QueriesAPI, HitLogicalRadius);
	if (!Metrics.IsSet())
	{
		return FInputRayHit();
	}

	// Closest point on the segment to the ray, then the ray parameter re-solved from it after clamping.
	// With W = RayOrigin - Start, E = SegmentDelta and unit D: S = (W.E - (W.D)(D.E)) / (E.E - (D.E)^2).
	const FVector ToStart = Ray.WorldRay.Origin - StartWorld;
	const double DirectionDotSegment = FVector::DotProduct(Ray.WorldRay.Direction, SegmentDelta);
	const double Denominator = SegmentLengthSquared - DirectionDotSegment * DirectionDotSegment;

	const double ToStartDotDirection = FVector::DotProduct(ToStart, Ray.WorldRay.Direction);
	const double ToStartDotSegment = FVector::DotProduct(ToStart, SegmentDelta);

	const double SegmentParameterAtRayOrigin = FMath::Clamp(ToStartDotSegment / SegmentLengthSquared, 0.0, 1.0);

	// Parallel leaves the line solve undefined, so the point nearest the ray origin stands in for it.
	const double SegmentParameter = (Denominator > UE_DOUBLE_SMALL_NUMBER)
		? FMath::Clamp((ToStartDotSegment - ToStartDotDirection * DirectionDotSegment) / Denominator, 0.0, 1.0)
		: SegmentParameterAtRayOrigin;

	FVector ClosestOnSegment = StartWorld + SegmentParameter * SegmentDelta;
	double RayParameter = FVector::DotProduct(ClosestOnSegment - Ray.WorldRay.Origin, Ray.WorldRay.Direction);

	// Clamping the ray invalidates the segment solve, which assumed the unclamped line.
	if (RayParameter < 0.0)
	{
		RayParameter = 0.0;
		ClosestOnSegment = StartWorld + SegmentParameterAtRayOrigin * SegmentDelta;
	}

	const FVector ClosestOnRay = Ray.WorldRay.Origin + Ray.WorldRay.Direction * RayParameter;

	// Evaluated where the pick landed, because the segment may run away from the camera.
	const double GrabRadius = GetWorldRadiusForPixelRadius(
		Metrics->CameraState, Metrics->ViewportWidth, ClosestOnSegment, Metrics->GrabPixelRadius);
	if (FVector::DistSquared(ClosestOnRay, ClosestOnSegment) > GrabRadius * GrabRadius)
	{
		return FInputRayHit();
	}

	return FInputRayHit(RayParameter);
}

FInputRayHit HitTestVisualizerHandleSphere(
	const FInputDeviceRay& Ray,
	const IToolsContextQueriesAPI* QueriesAPI,
	const FVector& HandleWorld,
	double HitLogicalRadius)
{
	using namespace VisualizerHandlesLocals;

	const TOptional<FGrabMetrics> Metrics = GetGrabMetrics(QueriesAPI, HitLogicalRadius);
	if (!Metrics.IsSet())
	{
		return FInputRayHit();
	}

	const double GrabRadius = GetWorldRadiusForPixelRadius(Metrics->CameraState, Metrics->ViewportWidth, HandleWorld, Metrics->GrabPixelRadius);

	const double RayParameter = FMath::Max(0.0, FVector::DotProduct(HandleWorld - Ray.WorldRay.Origin, Ray.WorldRay.Direction));
	const FVector ClosestOnRay = Ray.WorldRay.Origin + Ray.WorldRay.Direction * RayParameter;
	if (FVector::DistSquared(ClosestOnRay, HandleWorld) > GrabRadius * GrabRadius)
	{
		return FInputRayHit();
	}

	return FInputRayHit(RayParameter);
}

int32 FindVisualizerHandleUnderRay(
	const FInputDeviceRay& Ray,
	const IToolsContextQueriesAPI* QueriesAPI,
	const FTransform& HandleToWorld,
	TArrayView<const FVisualizerHandlePickTarget> Targets,
	FInputRayHit& OutHit)
{
	OutHit = FInputRayHit();

	int32 BestIndex = INDEX_NONE;
	bool bBestIsSegment = false;

	for (int32 Index = 0; Index < Targets.Num(); ++Index)
	{
		const FVisualizerHandlePickTarget& Target = Targets[Index];
		if (!Target.Placement.IsSet())
		{
			continue;
		}

		const FVisualizerHandle& Placement = Target.Placement.GetValue();
		const bool bIsSegment = Placement.LocalEndPosition.IsSet();
		const FVector StartWorld = HandleToWorld.TransformPosition(Placement.LocalPosition);

		const FInputRayHit Hit = bIsSegment
			? HitTestVisualizerHandleSegment(Ray, QueriesAPI, StartWorld,
				HandleToWorld.TransformPosition(Placement.LocalEndPosition.GetValue()), Target.HitLogicalRadius)
			: HitTestVisualizerHandleSphere(Ray, QueriesAPI, StartWorld, Target.HitLogicalRadius);

		if (!Hit.bHit)
		{
			continue;
		}

		bool bWins = false;
		if (BestIndex == INDEX_NONE)
		{
			bWins = true;
		}
		else if (bBestIsSegment != bIsSegment)
		{
			// A point is a target a few pixels wide placed deliberately; a segment stays easy to hit along
			// the rest of its length. So a point wins whichever is nearer, and depth only arbitrates
			// between handles of the same shape.
			bWins = bBestIsSegment;
		}
		else
		{
			bWins = Hit.HitDepth < OutHit.HitDepth;
		}

		if (bWins)
		{
			OutHit = Hit;
			bBestIsSegment = bIsSegment;
			BestIndex = Index;
		}
	}

	return BestIndex;
}

} // namespace UE::InteractiveVisualizers
