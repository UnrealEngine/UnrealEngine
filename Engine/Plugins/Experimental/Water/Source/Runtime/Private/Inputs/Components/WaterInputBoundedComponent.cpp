// Copyright Epic Games, Inc. All Rights Reserved.

#include "Inputs/Components/WaterInputBoundedComponent.h"

#include "WaterBodyComponent.h"
#include "WaterBodyManager.h"
#include "WaterModule.h"
#include "WaterSplineComponent.h"
#include "WaterSubsystem.h"
#include "Components/SplineComponent.h"
#include "GameFramework/Actor.h"
#include "Inputs/WaterInputProxy.h"
#include "Math/Box.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/Vector2D.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WaterInputBoundedComponent)

#if WITH_EDITOR
void UWaterInputBoundedComponent::OnRegister()
{
	Super::OnRegister();

	FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &UWaterInputBoundedComponent::OnObjectPropertyChanged);
}

void UWaterInputBoundedComponent::OnUnregister()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);

	Super::OnUnregister();
}
#endif

UE::Geometry::FOrientedBox3d UWaterInputBoundedComponent::GetWaterInputBounds() const
{
	if (!GetOwner())
	{
		return UE::Geometry::FOrientedBox3d(FVector::ZeroVector, FVector(-1.0));
	}

	UE::Geometry::FOrientedBox3d InputBounds;
	switch (BoundsMode)
	{
	case EWaterInputBoundsMode::FromActorBounds:
		InputBounds = UE::Water::MakeInputBoundsFromActor(*GetOwner());
		break;
	case EWaterInputBoundsMode::Radius:
	{
		const FVector Scale = GetComponentScale();
		const double ScaledRadius = FMath::Max(Radius, 1.0f) * FMath::Max(FMath::Abs(Scale.X), FMath::Abs(Scale.Y));
		const UE::Geometry::FFrame3d Frame(GetComponentLocation(), FRotator(0.0, GetComponentRotation().Yaw, 0.0).Quaternion());
		InputBounds = UE::Geometry::FOrientedBox3d(Frame, FVector(ScaledRadius, ScaledRadius, 0.0));
		break;
	}
	case EWaterInputBoundsMode::AreaFromSplineComponent:
	case EWaterInputBoundsMode::RibbonFromSplineComponent:
	{
		const USplineComponent* SplineComponent = GetOwner()->FindComponentByClass<USplineComponent>();
		if (!SplineComponent)
		{
			UE_LOGF(LogTemp, Warning, "No spline component on water input actor '%ls'", *GetOwner()->GetName());
			return UE::Geometry::FOrientedBox3d(FVector::ZeroVector, FVector(-1.0));
		}

		InputBounds = UE::Water::MakeInputBoundsFromComponent(*SplineComponent, GetComponentRotation().Yaw);
		if (BoundsMode == EWaterInputBoundsMode::RibbonFromSplineComponent && InputBounds.IsValid())
		{
			double MaxHalfWidth = 0.0;
			for (int32 Index = 0; Index < SplineComponent->GetNumberOfSplinePoints(); ++Index)
			{
				MaxHalfWidth = FMath::Max(MaxHalfWidth, 0.5 * SplineComponent->GetScaleAtSplinePoint(Index).Y);
			}

			InputBounds.Extents += FVector(MaxHalfWidth, MaxHalfWidth, 0.0);
		}

		break;
	}
	default:
		checkNoEntry();
		return UE::Geometry::FOrientedBox3d(FVector::ZeroVector, FVector(-1.0));
	}

	if (!InputBounds.IsValid())
	{
		return InputBounds;
	}

	// Surface height is independent of the input actor's height and tilt.
	FFloatInterval SurfaceZ(0.0f, 0.0f);
	if (FWaterBodyManager* Manager = UWaterSubsystem::GetWaterBodyManager(GetWorld()))
	{
		bool bHasSurface = false;
		Manager->ForEachWaterBodyComponent([&SurfaceZ, &bHasSurface](UWaterBodyComponent* Body)
		{
			FFloatInterval BodyZ(Body->GetConstantSurfaceZ(), Body->GetConstantSurfaceZ());
			const EWaterBodyType BodyType = Body->GetWaterBodyType();
			if (BodyType == EWaterBodyType::River || BodyType == EWaterBodyType::Transition)
			{
				if (const UWaterSplineComponent* Spline = Body->GetWaterSpline())
				{
					const FBox SplineBounds = Spline->CalcBounds(Spline->GetComponentTransform()).GetBox();
					BodyZ = FFloatInterval(float(SplineBounds.Min.Z), float(SplineBounds.Max.Z));
				}
			}

			SurfaceZ = bHasSurface ? FFloatInterval(FMath::Min(SurfaceZ.Min, BodyZ.Min), FMath::Max(SurfaceZ.Max, BodyZ.Max)) : BodyZ;
			bHasSurface = true;
			return true;
		});
	}

	const FFloatInterval Displacement = GetDisplacementZRange();
	const double MinZ = SurfaceZ.Min + Displacement.Min;
	const double MaxZ = SurfaceZ.Max + Displacement.Max;
	InputBounds.Frame.Origin.Z = 0.5 * (MinZ + MaxZ);
	InputBounds.Extents.Z = 0.5 * (MaxZ - MinZ);
	return InputBounds;
}

void UWaterInputBoundedComponent::FillProxyBoundsData(FWaterInputProxy& InOutProxy) const
{
	InOutProxy.SetBounds(GetWaterInputBounds());
	InOutProxy.BoundsMode = BoundsMode;

	if (BoundsMode == EWaterInputBoundsMode::AreaFromSplineComponent || BoundsMode == EWaterInputBoundsMode::RibbonFromSplineComponent)
	{
		if (const USplineComponent* SplineComponent = GetOwner()->FindComponentByClass<USplineComponent>())
		{
			// A ribbon is valid from a single segment; an area needs an actual polygon.
			const int32 MinNumPoints = BoundsMode == EWaterInputBoundsMode::RibbonFromSplineComponent ? 2 : 3;
			if (SplineComponent->GetSplinePointsPosition().Points.Num() >= MinNumPoints)
			{
				const FTransform SplineComponentTransform = SplineComponent->GetComponentTransform();

				const bool bCloseRibbon = BoundsMode == EWaterInputBoundsMode::RibbonFromSplineComponent && SplineComponent->IsClosedLoop();
				// Closed ribbons reserve the final slot for a copy of the first point.
				const uint32 MaxUniquePoints = FWaterInputProxy::MaxNumBoundsSplinePoints - (bCloseRibbon ? 1u : 0u);
				const uint32 NumSplinePoints = SplineComponent->GetSplinePointsPosition().Points.Num();
				if (NumSplinePoints > MaxUniquePoints)
				{
					UE_LOGF(LogWater, Warning, "Water input on actor '%ls' has %u spline points; this bounds mode uses only the first %u. Reduce the spline point count.",
						*GetOwner()->GetPathName(), NumSplinePoints, MaxUniquePoints);
				}

				InOutProxy.NumBoundsSplinePoints = FMath::Min(NumSplinePoints, MaxUniquePoints);

				for (uint32 Index = 0; Index < InOutProxy.NumBoundsSplinePoints; ++Index)
				{
					const FVector SplinePointPosLocal = SplineComponent->GetSplinePointsPosition().Points[Index].OutVal;
					const FVector SplinePointPosWorld = SplineComponentTransform.TransformPosition(SplinePointPosLocal);
					// Ribbon: per-point Y scale = band width (cm), Z scale = wave scale.
					const FVector SplinePointScale = SplineComponent->GetScaleAtSplinePoint(Index);
					InOutProxy.BoundsSplinePoints[Index] = FVector4d(SplinePointPosWorld.X, SplinePointPosWorld.Y, SplinePointScale.Y, SplinePointScale.Z);
				}

				if (bCloseRibbon)
				{
					InOutProxy.BoundsSplinePoints[InOutProxy.NumBoundsSplinePoints++] = InOutProxy.BoundsSplinePoints[0];
				}
			}
		}
	}
}

#if WITH_EDITOR
void UWaterInputBoundedComponent::OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InEvent)
{
	// Note: the global OnObjectPropertyChanged is broad, but USplineComponent's targeted GetOnSplineChanged() is still experimental (UE_EXPERIMENTAL 5.7) - revisit once that API stabilizes.
	if ((BoundsMode == EWaterInputBoundsMode::AreaFromSplineComponent || BoundsMode == EWaterInputBoundsMode::RibbonFromSplineComponent)
		&& Cast<USplineComponent>(InObject)
		&& GetOwner() && InObject == GetOwner()->FindComponentByClass<USplineComponent>())
	{
		DirtyRenderState();
	}
}
#endif

void UWaterInputBoundedComponent::SetBoundsMode(EWaterInputBoundsMode InBoundsMode)
{
	if (BoundsMode != InBoundsMode)
	{
		BoundsMode = InBoundsMode;
		DirtyRenderState();
	}
}
