// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeBodyVolumeHelpers.h"

#include "PhysicsEngine/BoxElem.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/ShapeElem.h"
#include "PhysicsEngine/SphereElem.h"
#include "PhysicsEngine/SphylElem.h"

#include "RelativeBodyPhysicsHelpers.h"

bool FRelativeBodyVolumeHelpers::BuildShapeFromPhysBody(
	FRelativeBodyVolumeShape& OutShape,
	const UPhysicsAsset* PhysAsset,
	FName BoneName,
	int32 ShapeIdx,
	bool bBoxAsEllipsoid)
{
	const FKShapeElem* ShapeElem = FRelativeBodyPhysHelpers::FindBodyShape(PhysAsset, BoneName, ShapeIdx);
	if (!ShapeElem)
	{
		return false;
	}

	const FTransform ElemTransform = ShapeElem->GetTransform();
	OutShape.Offset = ElemTransform.GetTranslation();
	OutShape.Rotation = ElemTransform.GetRotation();

	switch (ShapeElem->GetShapeType())
	{
	case EAggCollisionShape::Box:
		{
			const FKBoxElem* BoxElem = static_cast<const FKBoxElem*>(ShapeElem);
			// FKBoxElem::X/Y/Z are FULL box dimensions (see GetScaledVolume: X*Y*Z with no factor of 8).
			OutShape.Radius = FVector(BoxElem->X, BoxElem->Y, BoxElem->Z) * 0.5;
			OutShape.ShapeType = (bBoxAsEllipsoid) ? ERelativeBodyVolumeShapeType::Ellipsoid : ERelativeBodyVolumeShapeType::Box;
			return true;
		}
	case EAggCollisionShape::Sphere:
		{
			const FKSphereElem* SphereElem = static_cast<const FKSphereElem*>(ShapeElem);
			OutShape.Radius = FVector(SphereElem->Radius);
			OutShape.ShapeType = ERelativeBodyVolumeShapeType::Sphere;
			return true;
		}
	case EAggCollisionShape::Sphyl:
		{
			const FKSphylElem* SphylElem = static_cast<const FKSphylElem*>(ShapeElem);
			// Our capsule convention: Z = half-length of the CYLINDRICAL SEGMENT only (radius excluded),
			// X = Y = cap radius — matches FKSphylElem's own axis (Z) and its "Length is segment-only,
			// add Radius to both ends for total length" convention.
			OutShape.Radius = FVector(SphylElem->Radius, SphylElem->Radius, SphylElem->Length * 0.5);
			OutShape.ShapeType = ERelativeBodyVolumeShapeType::Capsule;
			return true;
		}
	default:
		// Convex / TaperedCapsule / LevelSet / etc. not supported.
		return false;
	}
}

FVector FRelativeBodyVolumeHelpers::ComputeSupportPoint(
	const FTransform& BoneTransform,
	const FRelativeBodyVolumeShape& Shape,
	const FVector& Direction)
{
	const FQuat VolumeRot = BoneTransform.GetRotation() * Shape.Rotation;
	const FVector Center = BoneTransform.TransformPosition(Shape.Offset);

	const FVector AxisX = VolumeRot.GetAxisX();
	const FVector AxisY = VolumeRot.GetAxisY();
	const FVector AxisZ = VolumeRot.GetAxisZ();

	const FVector& Extents = Shape.Radius;

	const double DotX = Direction | AxisX;
	const double DotY = Direction | AxisY;
	const double DotZ = Direction | AxisZ;

	switch (Shape.ShapeType)
	{
	case ERelativeBodyVolumeShapeType::HalfEllipsoid:
		{
			// Dome faces +Z local. Flat disc at Z=0.
			if (DotZ >= 0.0)
			{
				const double TermX = Extents.X * DotX;
				const double TermY = Extents.Y * DotY;
				const double TermZ = Extents.Z * DotZ;
				const double SumSq = TermX * TermX + TermY * TermY + TermZ * TermZ;
				if (SumSq > UE_KINDA_SMALL_NUMBER * UE_KINDA_SMALL_NUMBER)
				{
					const double InvHalfSpan = FMath::InvSqrt(SumSq);
					const FVector Gradient =
						AxisX * (Extents.X * TermX) +
						AxisY * (Extents.Y * TermY) +
						AxisZ * (Extents.Z * TermZ);
					return Center + Gradient * InvHalfSpan;
				}
				return Center;
			}
			else
			{
				// Direction faces flat side — support on equatorial disc (2D ellipse at Z=0).
				const double TermX = Extents.X * DotX;
				const double TermY = Extents.Y * DotY;
				const double SumSq = TermX * TermX + TermY * TermY;
				if (SumSq > UE_KINDA_SMALL_NUMBER * UE_KINDA_SMALL_NUMBER)
				{
					const double InvLen = FMath::InvSqrt(SumSq);
					return Center +
						AxisX * (Extents.X * TermX * InvLen) +
						AxisY * (Extents.Y * TermY * InvLen);
				}
				return Center;
			}
		}
	case ERelativeBodyVolumeShapeType::Ellipsoid:
		{
			const double TermX = Extents.X * DotX;
			const double TermY = Extents.Y * DotY;
			const double TermZ = Extents.Z * DotZ;
			const double SumSq = TermX * TermX + TermY * TermY + TermZ * TermZ;
			if (SumSq > UE_KINDA_SMALL_NUMBER * UE_KINDA_SMALL_NUMBER)
			{
				const double InvHalfSpan = FMath::InvSqrt(SumSq);
				const FVector Gradient =
					AxisX * (Extents.X * TermX) +
					AxisY * (Extents.Y * TermY) +
					AxisZ * (Extents.Z * TermZ);
				return Center + Gradient * InvHalfSpan;
			}
			return Center;
		}
	case ERelativeBodyVolumeShapeType::Capsule:
		{
			// Z-axis aligned: Z = cylindrical segment half-length, X = Y = cap radius.
			const double HalfLen = Extents.Z;
			const double Radius = Extents.X;
			const FVector ShiftedCenter = Center + AxisZ * (HalfLen * (DotZ >= 0.0 ? 1.0 : -1.0));
			return ShiftedCenter + Direction * Radius;
		}
	case ERelativeBodyVolumeShapeType::Sphere:
		{
			const double Radius = FMath::Max3(Extents.X, Extents.Y, Extents.Z);
			return Center + Direction * Radius;
		}
	case ERelativeBodyVolumeShapeType::Box:
	default:
		{
			const FVector SupportOffset =
				AxisX * Extents.X * (DotX >= 0.0 ? 1.0 : -1.0) +
				AxisY * Extents.Y * (DotY >= 0.0 ? 1.0 : -1.0) +
				AxisZ * Extents.Z * (DotZ >= 0.0 ? 1.0 : -1.0);
			return Center + SupportOffset;
		}
	}
}

double FRelativeBodyVolumeHelpers::ComputeVolumeSurfacePoints(
	FVector& OutSurfaceA,
	FVector& OutSurfaceB,
	FVector& OutDirection,
	const FTransform& BoneTransformA,
	const FRelativeBodyVolumeShape& ShapeA,
	const FTransform& BoneTransformB,
	const FRelativeBodyVolumeShape& ShapeB)
{
	const FVector CenterA = BoneTransformA.TransformPosition(ShapeA.Offset);
	const FVector CenterB = BoneTransformB.TransformPosition(ShapeB.Offset);

	FVector Dir = CenterB - CenterA;
	const double CenterDist = Dir.Size();
	// Centers (nearly) coincide — arbitrary direction, not necessarily a good choice but very unlikely degenerate case anyway
	Dir = (CenterDist < UE_KINDA_SMALL_NUMBER) ? FVector::ForwardVector : (Dir / CenterDist);

	OutDirection = Dir;
	// TODO: Plug in exact point distances for all non-ellipsoid cases (when we've generalized/fixed up the phys-asset/and or volume intersection code)
	OutSurfaceA = ComputeSupportPoint(BoneTransformA, ShapeA, Dir);
	OutSurfaceB = ComputeSupportPoint(BoneTransformB, ShapeB, -Dir);
	// Positive = penetration/overlap depth, negative/zero = gap — matches FBodyIntersectUtils::CalcIntersectionPairDelta.
	return FVector::DotProduct((OutSurfaceA - OutSurfaceB), Dir);
}

FVector FRelativeBodyVolumeHelpers::GetVolumeTranslation(const FRelativeBodyVolumeShape& Shape)
{
	return Shape.Offset;
}

FQuat FRelativeBodyVolumeHelpers::GetVolumeRotation(const FRelativeBodyVolumeShape& Shape)
{
	return Shape.Rotation;
}

FVector FRelativeBodyVolumeHelpers::GetVolumeOrientedScale(const FRelativeBodyVolumeShape& Shape)
{
	return Shape.Radius;
}
