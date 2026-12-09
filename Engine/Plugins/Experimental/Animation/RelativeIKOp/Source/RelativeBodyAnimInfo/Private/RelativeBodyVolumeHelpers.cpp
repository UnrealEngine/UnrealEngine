// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeBodyVolumeHelpers.h"

#include "PhysicsEngine/BoxElem.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/ShapeElem.h"
#include "PhysicsEngine/SphereElem.h"
#include "PhysicsEngine/SphylElem.h"

#include "RelativeBodyPhysicsHelpers.h"

bool FRelativeBodyVolumeHelpers::BuildVolumeFromPhysBody(
	FRelativeBodyVolumeShape& OutShape,
	const UPhysicsAsset* PhysAsset,
	FName BoneName,
	int32 ShapeIdx,
	bool bBoxAsEllipsoid)
{
	const FKShapeElem* ShapeElem = FRelativeBodyPhysHelpers::FindBodyShape(PhysAsset, BoneName, ShapeIdx);
	return BuildVolumeFromPhysShape(OutShape, ShapeElem, bBoxAsEllipsoid);
}

bool FRelativeBodyVolumeHelpers::BuildVolumeFromPhysShape(
		FRelativeBodyVolumeShape& OutShape,
		const FKShapeElem* ShapeElem,
		bool bBoxAsEllipsoid,
		const FTransform& RelativeTfm)
{
	if (!ShapeElem)
	{
		return false;
	}

	const FTransform ElemTransform = ShapeElem->GetTransform();
	OutShape.Offset = RelativeTfm.TransformPosition(ElemTransform.GetTranslation());
	OutShape.Rotation = RelativeTfm.TransformRotation(ElemTransform.GetRotation());

	const FVector RelativeScale = RelativeTfm.GetScale3D();
	switch (ShapeElem->GetShapeType())
	{
	case EAggCollisionShape::Box:
		{
			const FKBoxElem* BoxElem = static_cast<const FKBoxElem*>(ShapeElem);
			// FKBoxElem::X/Y/Z are FULL box dimensions (see GetScaledVolume: X*Y*Z with no factor of 8).
			OutShape.ScaleSize = FVector(BoxElem->X, BoxElem->Y, BoxElem->Z) * 0.5 * RelativeScale;
			OutShape.ShapeType = (bBoxAsEllipsoid) ? ERelativeBodyVolumeShapeType::Ellipsoid : ERelativeBodyVolumeShapeType::Box;
			return true;
		}
	case EAggCollisionShape::Sphere:
		{
			const FKSphereElem* SphereElem = static_cast<const FKSphereElem*>(ShapeElem);
			OutShape.ScaleSize = FVector(SphereElem->Radius) * RelativeScale;
			OutShape.ShapeType = ERelativeBodyVolumeShapeType::Sphere;
			return true;
		}
	case EAggCollisionShape::Sphyl:
		{
			const FKSphylElem* SphylElem = static_cast<const FKSphylElem*>(ShapeElem);
			// Our capsule convention: Z = X + half-length of the CYLINDRICAL SEGMENT only (radius excluded),
			// X = Y = cap radius — matches FKSphylElem's own axis (Z) and its "Length is segment-only,
			// add Radius to both ends for total length" convention.
			// TODO: Use converter similar to phys body clamping (should probably just fix length < 0 capsules)
			const double HalfLen = FMath::Max(0.5 * SphylElem->Length + SphylElem->Radius, 0.1);
			const double Radius = FMath::Clamp(SphylElem->Radius, 0.1, HalfLen);
			OutShape.ScaleSize = FVector(Radius, Radius, HalfLen) * RelativeScale;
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

	const FVector& Extents = Shape.ScaleSize;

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
			// Z-axis aligned: Z = X + cylindrical segment half-length, X = Y = cap radius.
			const double HalfLen = Extents.Z-Extents.X;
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

ERelativeBodyVolumePairType FRelativeBodyVolumeHelpers::GetRelativeBodyVolumePairType(
		bool &NeedInverse,
		const FRelativeBodyVolumeShape& ShapeElem1, 
		const FRelativeBodyVolumeShape& ShapeElem2)
{
	uint8 TypeIndex1 = static_cast<uint8>(ShapeElem1.ShapeType);
	uint8 TypeIndex2 = static_cast<uint8>(ShapeElem2.ShapeType);
	NeedInverse = TypeIndex1 > TypeIndex2;
	
	if (NeedInverse)
	{
		TypeIndex1 = static_cast<uint8>(ShapeElem2.ShapeType);
		TypeIndex2 = static_cast<uint8>(ShapeElem1.ShapeType);
	}
	uint8 PairTypeIndex =  TypeIndex2 * (TypeIndex2 + 1) / 2 + TypeIndex1;
	if (PairTypeIndex < static_cast<uint8>(ERelativeBodyVolumePairType::Unknown))
	{
		return static_cast<ERelativeBodyVolumePairType>(PairTypeIndex);
	}
	return ERelativeBodyVolumePairType::Unknown;
}


double FRelativeBodyVolumeHelpers::GetClosestPointsWithDelta(
		FVector& ClosestPointA,
		FVector& ClosestPointB,
		FVector& OutDeltaDir,
		const FTransform& BoneTransformA,
		const FRelativeBodyVolumeShape& ShapeA,
		const FTransform& BoneTransformB,
		const FRelativeBodyVolumeShape& ShapeB)
{
	double DeltaDist;
	bool bNeedInverse = false;
	const ERelativeBodyVolumePairType PairType = GetRelativeBodyVolumePairType(bNeedInverse, ShapeA, ShapeB);
	
	// Swap in/out values if we need to "invert" the points/shape structure
	FVector& OutPointA = (bNeedInverse) ? ClosestPointB : ClosestPointA;
	FVector& OutPointB = (bNeedInverse) ? ClosestPointA : ClosestPointB;
	const FTransform& InBoneTfmA = (bNeedInverse) ? BoneTransformB : BoneTransformA;
	const FTransform& InBoneTfmB = (bNeedInverse) ? BoneTransformA : BoneTransformB;
	const FRelativeBodyVolumeShape& InShapeA = (bNeedInverse) ? ShapeB : ShapeA;
	const FRelativeBodyVolumeShape& InShapeB = (bNeedInverse) ? ShapeA : ShapeB;
	
	switch (PairType)
	{
	case ERelativeBodyVolumePairType::SphereSphere:
		{
			DeltaDist = GetClosestPointsWithDelta_SphereSphere(OutPointA, OutPointB, OutDeltaDir, InBoneTfmA, InShapeA, InBoneTfmB, InShapeB);
			break;
		}

	case ERelativeBodyVolumePairType::SphereBox:
		{
			DeltaDist = GetClosestPointsWithDelta_SphereBox(OutPointA, OutPointB, OutDeltaDir, InBoneTfmA, InShapeA, InBoneTfmB, InShapeB);
			break;
		}
		
	case ERelativeBodyVolumePairType::SphereCapsule:
		{
			DeltaDist = GetClosestPointsWithDelta_SphereCapsule(OutPointA, OutPointB, OutDeltaDir, InBoneTfmA, InShapeA, InBoneTfmB, InShapeB);
			break;
		}

	case ERelativeBodyVolumePairType::BoxCapsule:
		{
			DeltaDist = GetClosestPointsWithDelta_BoxCapsule(OutPointA, OutPointB, OutDeltaDir, InBoneTfmA, InShapeA, InBoneTfmB, InShapeB);
			break;
		}
		
	case ERelativeBodyVolumePairType::CapsuleCapsule:
		{
			DeltaDist = GetClosestPointsWithDelta_CapsuleCapsule(OutPointA, OutPointB, OutDeltaDir, InBoneTfmA, InShapeA, InBoneTfmB, InShapeB);
			break;
		}

	default:
		{
			// TODO: Could do like 4-iters to get slightly better (linear so not GJK) projection for these cases
			DeltaDist = ComputeVolumeSurfacePoints(ClosestPointA, ClosestPointB, OutDeltaDir, BoneTransformA, ShapeA, BoneTransformB, ShapeB);
			// TODO: Replicate center->interior shared edge intersect code (only in box-cap for now)
			// For now just return the shared point on A
			if (DeltaDist > 0.0)
			{
				// TODO: Figure out the right protocol for this later (e.g. always the capsule or volA?)
				const double SmallEps = 1e-4;
				ClosestPointB = ClosestPointA + OutDeltaDir * SmallEps;
			}
			return DeltaDist;
		}
	}
	
	OutDeltaDir = (bNeedInverse) ? -OutDeltaDir : OutDeltaDir;
	return DeltaDist;
}

double FRelativeBodyVolumeHelpers::ComputeClosestFloorWeightedVolumes(
	double& OutDistOffset,
	FVector& OutWeightedPointA,
	FVector& OutWeightedFloor,
	const FTransform& SourceBoneTfmA,
	const FTransform& FloorTfm,
	TConstArrayView<FRelativeBodyVolumeShape> VolumesA,
	const double SmoothMinK,
	const double SourceScale,
	const double DistanceThreshold)
{
	double OutSignedDist = -UE_BIG_NUMBER;
	OutDistOffset = 0.0;
	OutWeightedPointA = FVector::ZeroVector;
	OutWeightedFloor = FVector::ZeroVector;
	
	bool bFirstIter = true;
	double SmoothedDist = 0.0;
	
	if (VolumesA.Num() == 0)
	{
		return OutSignedDist;
	}
	
	const FQuat FloorOrient = FloorTfm.GetRotation();
	const FVector FloorNormal = FloorOrient.RotateVector(FVector::UpVector);
	for (const FRelativeBodyVolumeShape& VolumeShape : VolumesA)
	{
		// Volume query needs shape data scaled to match the already-source-scaled bone positions
		const FRelativeBodyVolumeShape ScaledShapeA{
			VolumeShape.ShapeType,
			VolumeShape.Offset*SourceScale,
			VolumeShape.Rotation,
			VolumeShape.ScaleSize*SourceScale
		};
		
		// We compute the planar projection and actual gravity-dir constraint as part of special case floor-code in ComputePairConstraints
		const FVector SurfaceA = ComputeSupportPoint(SourceBoneTfmA, ScaledShapeA, -FloorNormal);
		const FVector PlaneVec = FloorTfm.GetTranslation() - SurfaceA;
		
		const double FloorDist = FVector::DotProduct(PlaneVec, FloorNormal);
			
		// TODO: Quadratic smoothmin isn't associative but it doesn't seem to matter much in testing so far
		if (bFirstIter)
		{
			SmoothedDist = FloorDist;
			OutWeightedPointA = SurfaceA;
		}
		else
		{
			// Use smoothmax instead of min since our sdf is backwards
			const double MaxH = FMath::Clamp(0.5 + 0.5*(SmoothedDist - FloorDist) / SmoothMinK, 0.0, 1.0);
			OutWeightedPointA = FMath::Lerp(SurfaceA, OutWeightedPointA, MaxH);
			// Quadratic blend the distance
			SmoothedDist = FMath::Lerp(FloorDist, SmoothedDist, MaxH) + SmoothMinK*MaxH*(1.0-MaxH);
		}
		
		// Keep real signed dist for output/correction in constraint setup
		OutSignedDist = FMath::Max(FloorDist, OutSignedDist);
		bFirstIter = false;
	}
	
	const FVector WeightedPlaneVec = FloorTfm.GetTranslation() - OutWeightedPointA;
	OutWeightedFloor = OutWeightedPointA + WeightedPlaneVec.ProjectOnToNormal(-FloorNormal);
	const double PointDist =  FVector::Distance(OutWeightedPointA, OutWeightedFloor);
	OutDistOffset = -FMath::Min(0.0, PointDist + OutSignedDist);
	
	return OutSignedDist;
}

double FRelativeBodyVolumeHelpers::ComputeClosestPairWeightedVolumes(
	double& OutDistOffset,
	FVector& OutWeightedPointA,
	FVector& OutWeightedPointB,
	const FTransform& SourceBoneTfmA,
	const FTransform& SourceBoneTfmB,
	TConstArrayView<FRelativeBodyVolumeShape> VolumesA,
	TConstArrayView<FRelativeBodyVolumeShape> VolumesB,
	const double SmoothMinK,
	const double SourceScale,
	const double DistanceThreshold)
{
	double OutSignedDist = -UE_BIG_NUMBER;
	OutDistOffset = 0.0;
	OutWeightedPointA = FVector::ZeroVector;
	OutWeightedPointB = FVector::ZeroVector;
	
	if (VolumesA.Num() == 0 || VolumesB.Num() == 0)
	{
		return OutSignedDist;
	}
	
	TBitArray<> bCheckVolume;
	bCheckVolume.SetNum(VolumesA.Num()*VolumesB.Num(), false);
	for (int32 VolIdxA = 0; VolIdxA < VolumesA.Num(); ++VolIdxA)
	{
		const FRelativeBodyVolumeShape& VolumeShapeA = VolumesA[VolIdxA];
		for (int32 VolIdxB = 0; VolIdxB < VolumesB.Num(); ++VolIdxB)
		{
			const FRelativeBodyVolumeShape& VolumeShapeB = VolumesB[VolIdxB];
			
			// Reject based on max spheres/threshold dist
			// TODO: Verify how useful this actually is in profiling
			const FVector CenterA = SourceBoneTfmA.TransformPosition(VolumeShapeA.Offset*SourceScale);
			const FVector CenterB = SourceBoneTfmB.TransformPosition(VolumeShapeB.Offset*SourceScale);
			const double MaxReachA = VolumeShapeA.ScaleSize.GetMax()*SourceScale;
			const double MaxReachB = VolumeShapeB.ScaleSize.GetMax()*SourceScale;
			const double CenterDistSq = FVector::DistSquared(CenterA, CenterB);
			const double RadThresh = DistanceThreshold + MaxReachA + MaxReachB;
			
			if (CenterDistSq > RadThresh*RadThresh)
			{
				continue;
			}
			
			const int32 HitIdx = VolIdxA*VolumesB.Num() + VolIdxB;
			bCheckVolume[HitIdx] = true;
		}
	}
	
	// Early-reject if all the sphere tests miss
	if (bCheckVolume.CountSetBits() == 0)
	{
		return OutSignedDist;
	}
	
	bool bFirstIter = true;
	double SmoothedDist = 0.0;
	for (int32 VolIdxA = 0; VolIdxA < VolumesA.Num(); ++VolIdxA)
	{
		const FRelativeBodyVolumeShape& VolumeShapeA = VolumesA[VolIdxA];
		// Volume query needs shape data scaled to match the already-source-scaled bone positions
		const FRelativeBodyVolumeShape ScaledShapeA{
			VolumeShapeA.ShapeType,
			VolumeShapeA.Offset*SourceScale,
			VolumeShapeA.Rotation,
			VolumeShapeA.ScaleSize*SourceScale
		};
		
		// TODO: Precompute or otherwise do a better job with this:
		const double ApproxVolA = VolumeShapeA.ScaleSize.X*VolumeShapeA.ScaleSize.Y*VolumeShapeA.ScaleSize.Z;
		
		for (int32 VolIdxB = 0; VolIdxB < VolumesB.Num(); ++VolIdxB)
		{
			const int32 HitIdx = VolIdxA*VolumesB.Num() + VolIdxB;
			// Skips if previous sphere test rejected
			if (!bCheckVolume[HitIdx])
			{
				continue;
			}
			
			const FRelativeBodyVolumeShape& VolumeShapeB = VolumesB[VolIdxB];
			const FRelativeBodyVolumeShape ScaledShapeB{
				VolumeShapeB.ShapeType,
				VolumeShapeB.Offset*SourceScale,
				VolumeShapeB.Rotation,
				VolumeShapeB.ScaleSize*SourceScale
			};
			
			FVector SurfaceA, SurfaceB, Direction;
			const double Dist = GetClosestPointsWithDelta(SurfaceA, SurfaceB, Direction, SourceBoneTfmA, ScaledShapeA, SourceBoneTfmB, ScaledShapeB);
			
			const double ApproxVolB = VolumeShapeB.ScaleSize.X*VolumeShapeB.ScaleSize.Y*VolumeShapeB.ScaleSize.Z;
			const double MeanLength = FMath::Pow(FMath::Min(ApproxVolA,ApproxVolB), 1.0/3.0) * SourceScale;
			const double ShapeRatio = FMath::Clamp(Dist / MeanLength, 0.0, 1.0);
			const double ShapeConf = 1.0 + ShapeRatio;
			const double AugmentedDist = Dist * ShapeConf;
			
			// TODO: Quadratic smoothmin isn't associative but it doesn't seem to matter much in testing so far
			if (bFirstIter)
			{
				SmoothedDist = AugmentedDist;
				OutWeightedPointA = SurfaceA;
				OutWeightedPointB = SurfaceB;
			}
			else
			{
				// Use smoothmax instead of min since our sdf is backwards
				const double MaxH = FMath::Clamp(0.5 + 0.5*(SmoothedDist - AugmentedDist) / SmoothMinK, 0.0, 1.0);
				OutWeightedPointA = FMath::Lerp(SurfaceA, OutWeightedPointA, MaxH);
				OutWeightedPointB = FMath::Lerp(SurfaceB, OutWeightedPointB, MaxH);
				// Quadratic blend the distance
				SmoothedDist = FMath::Lerp(AugmentedDist, SmoothedDist, MaxH) + SmoothMinK*MaxH*(1.0-MaxH);
			}
			
			// Keep real signed dist for output/correction in constraint setup
			OutSignedDist = FMath::Max(Dist, OutSignedDist);
			
			bFirstIter = false;
		}
	}
	
	const double PointDist =  FVector::Distance(OutWeightedPointA, OutWeightedPointB);
	OutDistOffset = -FMath::Min(0.0, PointDist + OutSignedDist);
	
	return OutSignedDist;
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
	return Shape.ScaleSize;
}

FTransform FRelativeBodyVolumeHelpers::GetVolumePackedTransform(const FRelativeBodyVolumeShape& Shape)
{
	return FTransform{Shape.Rotation, Shape.Offset, Shape.ScaleSize}; 
}

double FRelativeBodyVolumeHelpers::GetClosestPointsWithDelta_SphereSphere(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Sphere1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Sphere2)
{
	const double SphereRadius1 = BoneTransform1.GetScale3D().GetAbsMin() * Sphere1.ScaleSize.Z;
	const FVector WorldCenter1 = BoneTransform1.TransformPositionNoScale(Sphere1.Offset);
	const double SphereRadius2 = BoneTransform2.GetScale3D().GetAbsMin() * Sphere2.ScaleSize.Z;
	const FVector WorldCenter2 = BoneTransform2.TransformPositionNoScale(Sphere2.Offset);

	const FVector Delta = WorldCenter2 - WorldCenter1;
	const double DeltaLen = Delta.Size();
	const double DistToEdge = SphereRadius2 + SphereRadius1 - DeltaLen;
	// OutDeltaDir is push Shape1 away from Shape2
	OutDeltaDir = (DeltaLen>UE_SMALL_NUMBER) ? -Delta/DeltaLen : FVector::ZeroVector;
	
	const FVector SurfA = WorldCenter1 - OutDeltaDir * FMath::Min(SphereRadius1, DeltaLen);
	const FVector SurfB = WorldCenter2 + OutDeltaDir * FMath::Min(SphereRadius2, DeltaLen);
	if (DistToEdge > 0)
	{
		// Intersection
		const double SmallEps = 1e-4;
		const FVector MidPt = 0.5 * (SurfA + SurfB);
		ClosestPoint1 = MidPt - 0.5 * SmallEps * OutDeltaDir;
		ClosestPoint2 = MidPt + 0.5 * SmallEps * OutDeltaDir;
	}
	else
	{
		ClosestPoint1 = SurfA;
		ClosestPoint2 = SurfB;
	}
	return DistToEdge;
}

double FRelativeBodyVolumeHelpers::GetClosestPointsWithDelta_SphereBox(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Sphere1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Box2)
{
	const double SphereRadius1 = BoneTransform1.GetScale3D().GetAbsMin() * Sphere1.ScaleSize.Z;
	const FVector WorldCenter1 = BoneTransform1.TransformPositionNoScale(Sphere1.Offset);
	
	FTransform ShapeTfm2NoScale = BoneTransform2;
	ShapeTfm2NoScale.RemoveScaling();
	const FTransform LocalToWorldTM2 = FTransform(Box2.Rotation, Box2.Offset) * ShapeTfm2NoScale;
	const FVector SphereBoxWorldCenter2 = LocalToWorldTM2.InverseTransformPositionNoScale(WorldCenter1);
	const FVector HalfBoxXYZ = Box2.ScaleSize * BoneTransform2.GetScale3D();
	
	const FVector ClosestLocalPosition(FMath::Clamp<FVector::FReal>(SphereBoxWorldCenter2.X, -HalfBoxXYZ.X, HalfBoxXYZ.X), FMath::Clamp<FVector::FReal>(SphereBoxWorldCenter2.Y, -HalfBoxXYZ.Y, HalfBoxXYZ.Y), FMath::Clamp<double>(SphereBoxWorldCenter2.Z, -HalfBoxXYZ.Z, HalfBoxXYZ.Z));
	double DistToEdge = UE_BIG_NUMBER;
	
	const FVector Delta = SphereBoxWorldCenter2-ClosestLocalPosition;
	const double DeltaLen = Delta.Size();
	
	if (FMath::IsNearlyZero(DeltaLen))
	{
		const FVector DistBoxMax = HalfBoxXYZ - SphereBoxWorldCenter2;
		const FVector DistBoxMin = HalfBoxXYZ + SphereBoxWorldCenter2;
		for (int i = 0; i < 3; i++)
		{
			if (DistToEdge > DistBoxMax[i])
			{
				DistToEdge = DistBoxMax[i];
				OutDeltaDir = FVector::ZeroVector;
				OutDeltaDir[i] = 1;
			}
			if (DistToEdge > DistBoxMin[i])
			{
				DistToEdge = DistBoxMin[i];
				OutDeltaDir = FVector::ZeroVector;
				OutDeltaDir[i] = -1;
			}
		}
		DistToEdge += SphereRadius1;
	}
	else
	{
		DistToEdge = SphereRadius1 - DeltaLen;
		OutDeltaDir = Delta / DeltaLen;
	}
	
	OutDeltaDir = LocalToWorldTM2.TransformVectorNoScale(OutDeltaDir);
	
	const FVector SurfA = WorldCenter1 - OutDeltaDir * FMath::Min(SphereRadius1, DeltaLen);
	const FVector SurfB = LocalToWorldTM2.TransformPositionNoScale(ClosestLocalPosition);
	if (DistToEdge > 0) 
	{ 
		// Intersection
		const double SmallEps = 1e-4;
		const FVector MidPt = 0.5 * (SurfA + SurfB);
		ClosestPoint1 = MidPt - 0.5 * SmallEps * OutDeltaDir;
		ClosestPoint2 = MidPt + 0.5 * SmallEps * OutDeltaDir;
	}
	else
	{
		ClosestPoint1 = SurfA;
		ClosestPoint2 = SurfB;
	}
	
	return DistToEdge;
}

double FRelativeBodyVolumeHelpers::GetClosestPointsWithDelta_BoxBox(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Box1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Box2)
{
	// TODO: Warning for no implementation
	OutDeltaDir = FVector::ZeroVector;
	ClosestPoint1 = FVector::ZeroVector;
	ClosestPoint2 = FVector::ZeroVector;
	return 0;
}

double FRelativeBodyVolumeHelpers::GetClosestPointsWithDelta_SphereCapsule(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Sphere1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Capsule2)
{
	const double SphereRadius1 = BoneTransform1.GetScale3D().GetAbsMin() * Sphere1.ScaleSize.Z;

	FTransform ShapeTfm2NoScale = BoneTransform2;
	ShapeTfm2NoScale.RemoveScaling();
	const FTransform LocalToWorldTM2 = FTransform(Capsule2.Rotation, Capsule2.Offset) *  ShapeTfm2NoScale;
	const FVector Scale3DAbs2 = BoneTransform2.GetScale3D().GetAbs();
	const double CapsuleRadius2 = Capsule2.ScaleSize.X*Scale3DAbs2.X;
	const double CapsuleHalfLen2 = (Capsule2.ScaleSize.Z-Capsule2.ScaleSize.X)*Scale3DAbs2.Z;
	
	const FVector A1 = BoneTransform1.TransformPositionNoScale(Sphere1.Offset);
	const FVector B1 = LocalToWorldTM2.TransformPositionNoScale(FVector(0.f, 0.f, CapsuleHalfLen2));
	const FVector B2 = LocalToWorldTM2.TransformPositionNoScale(FVector(0.f, 0.f, -CapsuleHalfLen2));
	const FVector P2 = FMath::ClosestPointOnSegment(A1, B1, B2);

	const FVector Delta = P2 - A1;
	const double DeltaLen = Delta.Size();
	const double DistToEdge = CapsuleRadius2 + SphereRadius1 - DeltaLen;
	
	OutDeltaDir = (DeltaLen > UE_SMALL_NUMBER) ? - Delta / DeltaLen : FVector::ZeroVector;
	const FVector SurfA = A1 - OutDeltaDir * FMath::Min(SphereRadius1, DeltaLen);
	const FVector SurfB = P2 + OutDeltaDir * FMath::Min(CapsuleRadius2, DeltaLen);
	if (DistToEdge > 0)
	{
		// Intersection
		const double SmallEps = 1e-4;
		const FVector MidPt = 0.5 * (SurfA + SurfB);
		ClosestPoint1 = MidPt - 0.5 * SmallEps * OutDeltaDir;
		ClosestPoint2 = MidPt + 0.5 * SmallEps * OutDeltaDir;
	}
	else
	{
		ClosestPoint1 = SurfA;
		ClosestPoint2 = SurfB;
	}
	return DistToEdge;
}

double FRelativeBodyVolumeHelpers::GetClosestPointsWithDelta_BoxCapsule(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Box1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Capsule2)
{
	FTransform ShapeTfm1NoScale = BoneTransform1;
	ShapeTfm1NoScale.RemoveScaling();
	const FTransform LocalToWorldTM1 = FTransform(Box1.Rotation, Box1.Offset) * ShapeTfm1NoScale;
	const FVector HalfBoxXYZ1 = Box1.ScaleSize * BoneTransform1.GetScale3D();
	
	FTransform ShapeTfm2NoScale = BoneTransform2;
	ShapeTfm2NoScale.RemoveScaling();
	const FTransform LocalToWorldTM2 = FTransform(Capsule2.Rotation, Capsule2.Offset) * ShapeTfm2NoScale;
	const FVector Scale3DAbs2 = BoneTransform2.GetScale3D().GetAbs();
	const double CapsuleRadius2 = Capsule2.ScaleSize.X*Scale3DAbs2.X;
	const double CapsuleHalfLen2 = (Capsule2.ScaleSize.Z-Capsule2.ScaleSize.X)*Scale3DAbs2.Z;

	const FVector A1 = LocalToWorldTM1.InverseTransformPositionNoScale(LocalToWorldTM2.TransformPositionNoScale(FVector(0.f, 0.f, CapsuleHalfLen2)));
	const FVector A2 = LocalToWorldTM1.InverseTransformPositionNoScale(LocalToWorldTM2.TransformPositionNoScale(FVector(0.f, 0.f, -CapsuleHalfLen2)));

	// Assumes End is always DEFINITELY in box (which it is by design for our case
	auto FindAABBIntersect = [](const FVector& Start, const FVector& End, const FVector& HalfExtents)
	{
		// Return Start if it's already in the box
		if (FMath::Abs(Start.X) <= FMath::Abs(HalfExtents.X)
			&& FMath::Abs(Start.Y) <= FMath::Abs(HalfExtents.Y)
			&& FMath::Abs(Start.Z) <= FMath::Abs(HalfExtents.Z))
		{
			return 0.0;
		}
		
		const FVector Dir = End - Start;
		double t = 0.0;
		for (int32 Dim = 0; Dim < 3; ++Dim)
		{
			// Line doesn't move in this dim
			if (FMath::IsNearlyZero(Dir[Dim]))
			{
				continue;
			}
			
			const double ta = (-HalfExtents[Dim] - Start[Dim]) / Dir[Dim];
			const double tb = (HalfExtents[Dim] - Start[Dim]) / Dir[Dim];
			
			t = FMath::Max(t, FMath::Min(ta, tb));
		}
		
		return FMath::Clamp(t, 0.0, 1.0);
	};
	
	FVector PSeg, PBox;
	double Dist = SegmentDistToAABB(A1, A2, -HalfBoxXYZ1, HalfBoxXYZ1, PSeg, PBox);
	const FVector LocalNormal = (PBox-PSeg).GetSafeNormal();
	OutDeltaDir = LocalToWorldTM1.TransformVectorNoScale(LocalNormal);
	if (Dist >= CapsuleRadius2)
	{
		ClosestPoint1 = LocalToWorldTM1.TransformPositionNoScale(PBox);
		ClosestPoint2 = LocalToWorldTM1.TransformPositionNoScale(PSeg)+OutDeltaDir*CapsuleRadius2;
		return CapsuleRadius2-Dist;
	}
	
	const double SmallEps = 1e-4;
	const FVector SegMid = 0.5 * (A1 + A2);
	if (Dist > UE_SMALL_NUMBER)
	{
		double DistToEdge = CapsuleRadius2-Dist;
		const double t = FindAABBIntersect(SegMid, PBox, HalfBoxXYZ1);
		
		const FVector SharedPoint = FMath::Lerp(SegMid, PBox, t);
		
		ClosestPoint1 = LocalToWorldTM1.TransformPositionNoScale(SharedPoint)-OutDeltaDir*SmallEps;
		ClosestPoint2 = LocalToWorldTM1.TransformPositionNoScale(SharedPoint);

		return DistToEdge;
	}

	// TODO: We need to actually do the closest pushout check on segment for real
	// If fall into this case, intersection is definitely happening
	// Treat Capsule as a new AABB, find Overlap then push out along axis
	const FVector CapMin(
		FMath::Min(A1.X, A2.X)-CapsuleRadius2,
		FMath::Min(A1.Y, A2.Y)-CapsuleRadius2,
		FMath::Min(A1.Z, A2.Z)-CapsuleRadius2
	);
	const FVector CapMax(
		FMath::Max(A1.X, A2.X)+CapsuleRadius2,
		FMath::Max(A1.Y, A2.Y)+CapsuleRadius2,
		FMath::Max(A1.Z, A2.Z)+CapsuleRadius2
	);
	
	FVector DeltaDir = FVector::ZeroVector;
	double DistToEdge = UE_BIG_NUMBER;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		bool bPushPositive = (SegMid[Axis]>0); // Push capsule positive or negtive
		double Depth;
		if (bPushPositive)
		{
			Depth = HalfBoxXYZ1[Axis] - CapMin[Axis];
		}
		else
		{
			Depth = CapMax[Axis] + HalfBoxXYZ1[Axis];
		}
		
		if (Depth < DistToEdge)
		{
			DistToEdge = Depth;
			DeltaDir = FVector::ZeroVector;
			DeltaDir[Axis] = (bPushPositive ? -1.0 : 1.0);
		}
	}
	
	const double t = FindAABBIntersect(SegMid, PBox, HalfBoxXYZ1);
	
	const FVector SharedPoint = FMath::Lerp(SegMid, PBox, t);
	OutDeltaDir = LocalToWorldTM1.TransformVectorNoScale(DeltaDir);
	ClosestPoint1 = LocalToWorldTM1.TransformPositionNoScale(SharedPoint)-OutDeltaDir*SmallEps;
	ClosestPoint2 = LocalToWorldTM1.TransformPositionNoScale(SharedPoint);
	
	return DistToEdge;
}

double FRelativeBodyVolumeHelpers::GetClosestPointsWithDelta_CapsuleCapsule(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Capsule1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Capsule2)
{
	const FVector Scale3DAbs1 = BoneTransform1.GetScale3D().GetAbs();
	const double CapsuleRadius1 = Capsule1.ScaleSize.X*Scale3DAbs1.X;
	const double CapsuleHalfLen1 = (Capsule1.ScaleSize.Z-Capsule1.ScaleSize.X)*Scale3DAbs1.Z;
	const FTransform ShapeTfm1NoScale = FTransform(BoneTransform1.GetRotation(), BoneTransform1.GetTranslation());
	const FTransform LocalToWorldTM1 = FTransform(Capsule1.Rotation, Capsule1.Offset) * ShapeTfm1NoScale;

	const FVector Scale3DAbs2 = BoneTransform2.GetScale3D().GetAbs();
	const double CapsuleRadius2 = Capsule2.ScaleSize.X*Scale3DAbs2.X;
	const double CapsuleHalfLen2 = (Capsule2.ScaleSize.Z-Capsule2.ScaleSize.X)*Scale3DAbs2.Z;
	const FTransform ShapeTfm2NoScale = FTransform(BoneTransform2.GetRotation(), BoneTransform2.GetTranslation());
	const FTransform LocalToWorldTM2 = FTransform(Capsule2.Rotation, Capsule2.Offset) * ShapeTfm2NoScale;
	
	const FVector A1 = LocalToWorldTM1.TransformPositionNoScale(FVector(0.f, 0.f, CapsuleHalfLen1));
	const FVector A2 = LocalToWorldTM1.TransformPositionNoScale(FVector(0.f, 0.f, -CapsuleHalfLen1));
	const FVector B1 = LocalToWorldTM2.TransformPositionNoScale(FVector(0.f, 0.f, CapsuleHalfLen2));
	const FVector B2 = LocalToWorldTM2.TransformPositionNoScale(FVector(0.f, 0.f, -CapsuleHalfLen2));
	FVector P1, P2;
	FMath::SegmentDistToSegmentSafe(A1, A2, B1, B2, P1, P2);

	const FVector Delta = P2 - P1;
	const double DeltaLen = Delta.Size();
	const double DistToEdge = CapsuleRadius1 + CapsuleRadius2 - DeltaLen;
	
	OutDeltaDir = (DeltaLen > UE_SMALL_NUMBER) ? - Delta / DeltaLen : FVector::ZeroVector;
	const FVector SurfA = P1 - OutDeltaDir * FMath::Min(CapsuleRadius1, DeltaLen);
	const FVector SurfB = P2 + OutDeltaDir * FMath::Min(CapsuleRadius2, DeltaLen);
	if (DistToEdge > 0)
	{
		// Intersection
		const double SmallEps = 1e-4;
		const FVector MidPt = 0.5 * (SurfA + SurfB);
		ClosestPoint1 = MidPt - 0.5*SmallEps*OutDeltaDir;
		ClosestPoint2 = MidPt + 0.5*SmallEps*OutDeltaDir;
	}
	else
	{
		ClosestPoint1 = SurfA;
		ClosestPoint2 = SurfB;
	}
	
	return DistToEdge;
}

double FRelativeBodyVolumeHelpers::SegmentDistToAABB(
	const FVector& A1, const FVector& A2,
	const FVector& BoxMin, const FVector& BoxMax,
	FVector& OutSeg, FVector& OutBox)
{
	// heuristic: try endpoints, the center projection, and orthogonal face hits
	FVector BestS = A1;
	FVector BestB(FMath::Clamp<FVector::FReal>(A1.X, BoxMin.X, BoxMax.X), FMath::Clamp<FVector::FReal>(A1.Y, BoxMin.Y, BoxMax.Y), FMath::Clamp<FVector::FReal>(A1.Z, BoxMin.Z, BoxMax.Z));
	double bestD2 = FVector::DistSquared(BestS, BestB);

	auto Consider = [&](const FVector& S, const FVector& C) {
			const double d2 = FVector::DistSquared(S, C);
			if (d2 < bestD2) { bestD2 = d2; BestS = S; BestB = C; }
	};

	// endpoints B
	Consider(A2, FVector(FMath::Clamp<FVector::FReal>(A2.X, BoxMin.X, BoxMax.X), FMath::Clamp<FVector::FReal>(A2.Y, BoxMin.Y, BoxMax.Y), FMath::Clamp<FVector::FReal>(A2.Z, BoxMin.Z, BoxMax.Z)));

	// segment point near box center
	const FVector Center = 0.5f * (BoxMin + BoxMax);
	const FVector P = FMath::ClosestPointOnSegment(Center, A1, A2);
	Consider(P, FVector(FMath::Clamp<FVector::FReal>(P.X, BoxMin.X, BoxMax.X), FMath::Clamp<FVector::FReal>(P.Y, BoxMin.Y, BoxMax.Y), FMath::Clamp<FVector::FReal>(P.Z, BoxMin.Z, BoxMax.Z)));

	// orthogonal face candidates
	const FVector A1A2 = A2 - A1;
	auto ConsiderFace = [&](int axis, double value) {
			const double dir = (axis==0? A1A2.X : axis==1? A1A2.Y : A1A2.Z);
			if (FMath::IsNearlyZero(dir))
			{
				return;
			}
			const double a0 = (axis==0? A1.X : axis==1? A1.Y : A1.Z);
			const double t  = (value - a0) / dir;
			if (t < 0.0 || t > 1.0)
			{
				return;
			}
			FVector S = A1 + t * A1A2;
			// check other two axes in range
			int u=(axis+1)%3, v=(axis+2)%3;
			auto Get=[&](const FVector& V,int k)->double{ return k==0?V.X:k==1?V.Y:V.Z; };
			if ( Get(S,u) >= Get(BoxMin,u) && Get(S,u) <= Get(BoxMax,u) &&
				 Get(S,v) >= Get(BoxMin,v) && Get(S,v) <= Get(BoxMax,v) )
			{
				FVector C = S;
				if (axis==0) C.X = value;
				else if (axis==1) C.Y = value;
				else              C.Z = value;
				Consider(S, C);
			}
	};
	ConsiderFace(0, BoxMin.X); ConsiderFace(0, BoxMax.X);
	ConsiderFace(1, BoxMin.Y); ConsiderFace(1, BoxMax.Y);
	ConsiderFace(2, BoxMin.Z); ConsiderFace(2, BoxMax.Z);

	OutSeg = BestS;
	OutBox = BestB;
	
	return FMath::Sqrt(bestD2);
}