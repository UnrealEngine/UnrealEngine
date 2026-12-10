// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Inputs/WaterInputProxy.h"

#include "RenderGraphBuilder.h"
#include "Containers/Array.h"
#include "Inputs/WaterInputBounds.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FWaterInputBoundsParameters, "WaterInputBounds");

void FWaterInputProxy::SetBounds(const UE::Geometry::FOrientedBox3d& InBounds)
{
	Bounds = InBounds;
	BoundsAABB = Bounds.IsValid() ? static_cast<FBox>(Bounds) : FBox(ForceInit);
}

float FWaterInputProxy::ComputeWeight(TConstArrayView<FVector> InObserverPositions) const
{
	if (MaxDistance < 0.0f || InObserverPositions.IsEmpty())
	{
		return 1.0f;
	}

	double NearestDistanceSquared = TNumericLimits<double>::Max();
	for (const FVector& ObserverPosition : InObserverPositions)
	{
		NearestDistanceSquared = FMath::Min(NearestDistanceSquared, BoundsAABB.ComputeSquaredDistanceToPoint(ObserverPosition));
	}

	const double NearestDistance = FMath::Sqrt(NearestDistanceSquared);

	if (NearestDistance >= MaxDistance)
	{
		return 0.0f;
	}

	// Full weight until the feather zone, then a linear ramp reaching zero at MaxDistance.
	const double FeatherStart = MaxDistance * (1.0 - FMath::Clamp(MaxDistanceFeather, 0.0f, 1.0f));
	if (NearestDistance <= FeatherStart)
	{
		return 1.0f;
	}

	return static_cast<float>((MaxDistance - NearestDistance) / FMath::Max(MaxDistance - FeatherStart, UE_DOUBLE_SMALL_NUMBER));
}

TRDGUniformBufferRef<FWaterInputBoundsParameters> FWaterInputProxy::CreateWaterInputBoundsUniformBuffer(
	FRDGBuilder& InGraphBuilder, const FVector& InPreViewTranslation, float InInputWeight) const
{
	FWaterInputBoundsParameters* Parameters = InGraphBuilder.AllocParameters<FWaterInputBoundsParameters>();

	// Translate in double before narrowing so the footprint and target texels share one coordinate space.
	Parameters->BoxCenterViewRelative = FVector2f(FVector2D(Bounds.Center() + InPreViewTranslation));
	Parameters->BoxHalfExtent = Bounds.IsValid() ? FVector2f(FVector2D(Bounds.Extents)) : FVector2f::ZeroVector;
	Parameters->BoxAxisX = FVector2f(FVector2D(Bounds.AxisX()));
	Parameters->Feather = Feather;
	Parameters->Weight = Bounds.IsValid() ? Weight * InInputWeight : 0.0f;
	Parameters->BoundsMode = (uint32)BoundsMode;

	// Upload the spline points view-relative; a 1-element null buffer when the input has no spline bounds,
	// so the parameter can always be bound.
	const bool bSplineBounds = BoundsMode == EWaterInputBoundsMode::AreaFromSplineComponent || BoundsMode == EWaterInputBoundsMode::RibbonFromSplineComponent;
	if (bSplineBounds && NumBoundsSplinePoints > 0)
	{
		ensureMsgf(NumBoundsSplinePoints <= MaxNumBoundsSplinePoints, TEXT("Water input has %u spline points; clamping to %u."),
			NumBoundsSplinePoints, MaxNumBoundsSplinePoints);
		const uint32 NumPointsToUpload = FMath::Min(NumBoundsSplinePoints, MaxNumBoundsSplinePoints);
		Parameters->NumBoundsSplinePoints = NumPointsToUpload;

		TArray<FVector4f, TInlineAllocator<MaxNumBoundsSplinePoints>> ViewRelativePoints;
		ViewRelativePoints.Reserve(NumPointsToUpload);
		for (uint32 Index = 0; Index < NumPointsToUpload; ++Index)
		{
			const FVector4d& Point = BoundsSplinePoints[Index];
			ViewRelativePoints.Add(FVector4f(float(Point.X + InPreViewTranslation.X), float(Point.Y + InPreViewTranslation.Y), float(Point.Z), float(Point.W)));
		}

		FRDGBufferRef BoundsSplinePointsBuffer = InGraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), NumPointsToUpload), TEXT("WaterInput::BoundsSplinePoints"));
		InGraphBuilder.QueueBufferUpload(BoundsSplinePointsBuffer, MakeArrayView(ViewRelativePoints));
		Parameters->BoundsSplinePointsViewRelative = InGraphBuilder.CreateSRV(BoundsSplinePointsBuffer);
	}
	else
	{
		Parameters->NumBoundsSplinePoints = 0;

		FRDGBufferRef BoundsSplinePointsBuffer = InGraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), 1), TEXT("WaterInput::NullBoundsSplinePoints"));
		const FVector4f NullVector = FVector4f(0, 0, 0, 0);
		InGraphBuilder.QueueBufferUpload(BoundsSplinePointsBuffer, MakeArrayView(&NullVector, 1));
		Parameters->BoundsSplinePointsViewRelative = InGraphBuilder.CreateSRV(BoundsSplinePointsBuffer);
	}

	return InGraphBuilder.CreateUniformBuffer(Parameters);
}
