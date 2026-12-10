// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Inputs/Components/WaterInputBoundedComponent.h"

#include "WaterBodyComponent.h"
#include "WaterBodyManager.h"
#include "WaterModule.h"
#include "WaterSubsystem.h"
#include "Components/SplineComponent.h"
#include "GameFramework/Actor.h"
#include "Inputs/WaterInputProxy.h"
#include "Math/Box.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/Vector2D.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WaterInputBoundedComponent)

void UWaterInputBoundedComponent::OnRegister()
{
	Super::OnRegister();

#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &UWaterInputBoundedComponent::OnObjectPropertyChanged);
#endif
	RefreshBoundsObservers();
}

void UWaterInputBoundedComponent::RefreshBoundsObservers()
{
	if (AActor* Owner = GetOwner())
	{
		USplineComponent* Spline = Owner->FindComponentByClass<USplineComponent>();
		if (Spline != ObservedSpline.Get())
		{
			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			if (USplineComponent* PreviousSpline = ObservedSpline.Get())
			{
				PreviousSpline->GetOnSplineChanged().RemoveAll(this);
			}

			ObservedSpline = Spline;
			if (Spline)
			{
				Spline->GetOnSplineChanged().AddUObject(this, &UWaterInputBoundedComponent::OnBoundsChanged);
			}
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		}

		Owner->ForEachComponent<UPrimitiveComponent>(false, [this](UPrimitiveComponent* Component)
		{
			if (!ObservedBoundsComponents.Contains(Component))
			{
				Component->TransformUpdated.AddUObject(this, &UWaterInputBoundedComponent::OnBoundsTransformChanged);
				ObservedBoundsComponents.Add(Component);
			}
		});
	}
}

void UWaterInputBoundedComponent::UpdateWaterZone(bool bReassign)
{
	if (IsRegistered())
	{
		// Initial assignment runs after owner registration, when later-created bounds components are available too.
		RefreshBoundsObservers();
	}

	Super::UpdateWaterZone(bReassign);
}

void UWaterInputBoundedComponent::OnUnregister()
{
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
#endif
	if (USplineComponent* Spline = ObservedSpline.Get())
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		Spline->GetOnSplineChanged().RemoveAll(this);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	ObservedSpline.Reset();
	for (const TWeakObjectPtr<UPrimitiveComponent>& Component : ObservedBoundsComponents)
	{
		if (Component.IsValid())
		{
			Component->TransformUpdated.RemoveAll(this);
		}
	}

	ObservedBoundsComponents.Reset();

	Super::OnUnregister();
}

UE::Geometry::FOrientedBox3d UWaterInputBoundedComponent::GetWaterInputFootprint() const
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

	return InputBounds;
}

FBox2D UWaterInputBoundedComponent::GetWaterInputZoneBounds() const
{
	const UE::Geometry::FOrientedBox3d Footprint = GetWaterInputFootprint();
	if (!Footprint.IsValid())
	{
		return FBox2D(ForceInit);
	}

	const FBox InputBounds(Footprint);
	return FBox2D(FVector2D(InputBounds.Min), FVector2D(InputBounds.Max));
}

UE::Geometry::FOrientedBox3d UWaterInputBoundedComponent::GetWaterInputBounds() const
{
	UE::Geometry::FOrientedBox3d InputBounds = GetWaterInputFootprint();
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
			const FFloatInterval BodyZ = Body->GetSurfaceZRange();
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
void UWaterInputBoundedComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	const FName Name = PropertyChangedEvent.GetPropertyName();
	if (Name == GET_MEMBER_NAME_CHECKED(UWaterInputBoundedComponent, Radius) || Name == GET_MEMBER_NAME_CHECKED(UWaterInputBoundedComponent, BoundsMode))
	{
		UpdateWaterZone();
	}
}

void UWaterInputBoundedComponent::OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InEvent)
{
	// Actor bounds also depend on sibling primitive geometry edits, such as mesh replacement or box extents.
	const UPrimitiveComponent* Component = Cast<UPrimitiveComponent>(InObject);
	if (BoundsMode == EWaterInputBoundsMode::FromActorBounds && Component && Component->GetOwner() == GetOwner())
	{
		DirtyRenderState();
		UpdateWaterZone();
	}
}
#endif

void UWaterInputBoundedComponent::SetBoundsMode(EWaterInputBoundsMode InBoundsMode)
{
	if (BoundsMode != InBoundsMode)
	{
		BoundsMode = InBoundsMode;
		UpdateWaterZone();
		DirtyRenderState();
	}
}

void UWaterInputBoundedComponent::OnBoundsChanged()
{
	if (GetOwner() && GetOwner()->HasActorRegisteredAllComponents())
	{
		UpdateWaterZone();
		DirtyRenderState();
	}
}

void UWaterInputBoundedComponent::OnBoundsTransformChanged(USceneComponent* Component, EUpdateTransformFlags Flags, ETeleportType Teleport)
{
	if (BoundsMode == EWaterInputBoundsMode::FromActorBounds || Component == ObservedSpline.Get())
	{
		OnBoundsChanged();
	}
}
