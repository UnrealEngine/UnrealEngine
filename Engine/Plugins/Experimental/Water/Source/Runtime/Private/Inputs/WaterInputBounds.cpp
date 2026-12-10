// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Inputs/WaterInputBounds.h"

#include "WaterModule.h"
#include "Components/PrimitiveComponent.h"
#include "GameFramework/Actor.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Quat.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"

namespace
{
	FBox ProjectComponentBounds(const UPrimitiveComponent& Component, const FVector& Origin, const FQuat& InverseYaw)
	{
		// Avoid inverse actor scale: composing rotated non-uniform scales as FTransforms can lose shear.
		const FTransform& Transform = Component.GetComponentTransform();
		const FVector Scale = Transform.GetScale3D();
		if (Scale.X == 0.0 || Scale.Y == 0.0 || Scale.Z == 0.0)
		{
			UE_LOGF(LogWater, Warning, "Cannot derive water input bounds from '%ls': scale %ls has a zero axis. Set all scale axes nonzero to enable this input.", *Component.GetPathName(), *Scale.ToString());
			return FBox(ForceInit);
		}

		const FTransform ComponentToYaw(InverseYaw * Transform.GetRotation(), InverseYaw.RotateVector(Transform.GetLocation() - Origin), Transform.GetScale3D());
		return Component.CalcBounds(ComponentToYaw).GetBox();
	}

	UE::Geometry::FOrientedBox3d MakeProjectedBounds(const FBox& ProjectedBox, const FVector& Origin, const FQuat& Yaw)
	{
		return ProjectedBox.IsValid
			? UE::Geometry::FOrientedBox3d(UE::Geometry::FFrame3d(Origin + Yaw.RotateVector(ProjectedBox.GetCenter()), Yaw), ProjectedBox.GetExtent())
			: UE::Geometry::FOrientedBox3d(FVector::ZeroVector, FVector(-1.0));
	}
}

UE::Geometry::FOrientedBox3d UE::Water::MakeInputBoundsFromActor(const AActor& Actor)
{
	const FVector Origin = Actor.GetActorLocation();
	const FQuat Yaw = FRotator(0.0, Actor.GetActorRotation().Yaw, 0.0).Quaternion();
	FBox ProjectedBox(ForceInit);
	bool bValidBounds = true;

	Actor.ForEachComponent<UPrimitiveComponent>(false, [&ProjectedBox, &bValidBounds, Origin, InverseYaw = Yaw.Inverse()](const UPrimitiveComponent* Component)
	{
		if (bValidBounds && Component->IsRegistered())
		{
			const FBox ComponentBounds = ProjectComponentBounds(*Component, Origin, InverseYaw);
			bValidBounds = ComponentBounds.IsValid != 0;
			ProjectedBox += ComponentBounds;
		}
	});

	return MakeProjectedBounds(bValidBounds ? ProjectedBox : FBox(ForceInit), Origin, Yaw);
}

UE::Geometry::FOrientedBox3d UE::Water::MakeInputBoundsFromComponent(const UPrimitiveComponent& Component, double YawDegrees)
{
	const FVector Origin = Component.GetComponentLocation();
	const FQuat Yaw = FRotator(0.0, YawDegrees, 0.0).Quaternion();
	return MakeProjectedBounds(ProjectComponentBounds(Component, Origin, Yaw.Inverse()), Origin, Yaw);
}

FVector2D UE::Water::GetInputBoundsUV(const Geometry::FOrientedBox3d& Bounds, const FVector& Position)
{
	const FVector Local = Bounds.Frame.ToFramePoint(Position);
	return FVector2D(Bounds.Extents.X > 0.0 ? 0.5 + Local.X / (2.0 * Bounds.Extents.X) : 0.5, Bounds.Extents.Y > 0.0 ? 0.5 + Local.Y / (2.0 * Bounds.Extents.Y) : 0.5);
}
