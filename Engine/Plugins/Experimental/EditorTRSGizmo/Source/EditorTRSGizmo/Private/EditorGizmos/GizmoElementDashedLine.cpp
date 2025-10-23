// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoElementDashedLine.h"

#include "BaseGizmos/GizmoMath.h"
#include "BaseGizmos/GizmoUtil.h"
#include "EditorGizmos/EditorGizmoMath.h"
#include "Math/Ray.h"
#include "Math/UnrealMathUtility.h"
#include "PrimitiveDrawingUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GizmoElementDashedLine)

void UGizmoElementDashedLine::Render(IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState)
{
	if (!ensure(RenderAPI))
	{
		return;
	}
	
	FRenderTraversalState CurrentRenderState(RenderState);
	const bool bVisibleViewDependent = UpdateRenderState(RenderAPI, Base, CurrentRenderState);

	if (bVisibleViewDependent)
	{
		ComputeProjectedVertices(RenderState.LocalToWorldTransform, RenderAPI->GetSceneView(), CurrentRenderState.PixelToWorldScale);

		const FSceneView* View = RenderAPI->GetSceneView();
		if (!ensure(View))
		{
			return;
		}

		const float CurrentLineThickness = GetCurrentLineThickness(View->IsPerspectiveProjection(), View->FOV);
		const FColor LineColor = CurrentRenderState.GetCurrentLineColor().ToFColor(true);

		// Boost depth bias for lines to avoid z-fighting with the fill (of this or other elements)
		const float LineDepthBias = 1.0f + CurrentLineThickness;

		FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();

		for (int32 VertexIndex = 0; VertexIndex < ProjectedVertices.Num() - 1; VertexIndex += 2)
		{
			const FVector& A = ProjectedVertices[VertexIndex];
			const FVector& B = ProjectedVertices[VertexIndex + 1];
			PDI->DrawLine(A, B, LineColor, SDPG_Foreground, CurrentLineThickness, LineDepthBias, bScreenSpaceLine);
		}
	}
}

FInputRayHit UGizmoElementDashedLine::LineTrace(const UGizmoViewContext* ViewContext, const FLineTraceTraversalState& LineTraceState, const FVector& RayOrigin, const FVector& RayDirection, FLineTraceOutput& OutLineTraceOutput)
{
	FLineTraceTraversalState CurrentLineTraceState(LineTraceState);
	const bool bHittableViewDependent = UpdateLineTraceState(ViewContext, Base, CurrentLineTraceState);

	if (bHittableViewDependent)
	{
		const double PixelHitThresholdAdjust = CurrentLineTraceState.PixelToWorldScale * PixelHitDistanceThreshold;

		const FVector WorldStart = CurrentLineTraceState.LocalToWorldTransform.TransformPosition(FVector::ZeroVector);
		const FVector LocalEnd = Direction * Length;
		const FVector WorldEnd = CurrentLineTraceState.LocalToWorldTransform.TransformPosition(LocalEnd);

		const FRay Ray(RayOrigin, RayDirection);
		const FVector RayB = Ray.Origin + Ray.Direction * 100000.0f; // arbitrary large distance, to avoid numerical issues

		FVector HitPointA = Ray.Origin;
		FVector HitPointB = WorldStart;
		FMath::SegmentDistToSegmentSafe(Ray.Origin, RayB, WorldStart, WorldEnd, HitPointA, HitPointB);
		if (HitPointA.Equals(Ray.Origin))
		{
			// Not hit
			return FInputRayHit();
		}

		const double HitDepth = FVector::Distance(HitPointA, HitPointB);
		if (HitDepth < PixelHitThresholdAdjust)
		{
			return MakeRayHit(HitDepth, OutLineTraceOutput);
		}
	}

	return FInputRayHit();
}

void UGizmoElementDashedLine::SetBase(FVector InBase)
{
	Base = InBase;
}

FVector UGizmoElementDashedLine::GetBase() const
{
	return Base;
}

void UGizmoElementDashedLine::SetLength(const float& InLength)
{
	Length = InLength;
}

float UGizmoElementDashedLine::GetLength() const
{
	return Length;
}

void UGizmoElementDashedLine::SetDirection(const FVector& InDirection)
{
	Direction = InDirection.GetSafeNormal();
}

FVector UGizmoElementDashedLine::GetDirection() const
{
	return Direction;
}

void UGizmoElementDashedLine::SetDashParameters(const float InDashLength, const TOptional<float>& InGapLength)
{
	DashLength = InDashLength;
	DashGapLength = InGapLength.Get(InDashLength);
}

void UGizmoElementDashedLine::GetDashParameters(float& OutDashLength, float& OutGapLength) const
{
	OutDashLength = DashLength;
	OutGapLength = DashGapLength;
}

void UGizmoElementDashedLine::ComputeProjectedVertices(const FTransform& InLocalToWorldTransform, const FSceneView* InSceneView, const double InPixelToWorldScale)
{
	const FVector WorldStart = InLocalToWorldTransform.TransformPosition(FVector::ZeroVector);
	const FVector WorldDirection = InLocalToWorldTransform.TransformVectorNoScale(Direction);

	// Compensate for screen-space, if necessary
	const float DashScale =
		bScreenSpaceLine
		? 1.0f / static_cast<float>(InPixelToWorldScale)
		: 1.0f;

	float DashAndGapLength = DashLength + DashGapLength;
	DashAndGapLength /= DashScale;
	
	const float NumDashesF = Length / DashAndGapLength;
	const int32 NumDashes = FMath::FloorToInt32(NumDashesF);
	const float LastDashLength = FMath::Frac(NumDashesF);

	ProjectedVertices.Reset();
	ProjectedVertices.Reserve(NumDashes * 2); // 2 vertices per dash

	for (int32 DashIndex = 0; DashIndex <= NumDashes; ++DashIndex)
	{
		const FVector A = WorldStart + WorldDirection * DashAndGapLength * DashIndex;
		const FVector B = A + WorldDirection * (DashLength / DashScale);
		ProjectedVertices.Add(A);
		ProjectedVertices.Add(B);
	}

	// Last Dash
	{
		const FVector A = WorldStart + WorldDirection * DashAndGapLength * NumDashes;
		const FVector B = A + WorldDirection * LastDashLength;
		ProjectedVertices.Add(A);
		ProjectedVertices.Add(B);
	}
}
