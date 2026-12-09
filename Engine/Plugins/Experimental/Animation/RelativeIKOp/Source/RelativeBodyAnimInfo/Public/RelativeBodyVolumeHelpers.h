// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Math/Transform.h"
#include "Math/Vector.h"

#include "RelativeBodyVolumeShape.h"

#define UE_API RELATIVEBODYANIMINFO_API

struct FKShapeElem;
class UPhysicsAsset;

enum class ERelativeBodyVolumePairType : uint8 
{
	SphereSphere,
	SphereBox,
	BoxBox,
	SphereCapsule,
	BoxCapsule,
	CapsuleCapsule,
	
	Unknown
};

struct FRelativeBodyVolumeHelpers
{
	// Create an FRelativeBodyVolumeShape (incl. shape type) from a physics asset body's shape element — exact copy of the phys shape's transform/extents
	// Returns false if the body/shape is invalid or phys shape type isn't one of the supported types (Box/Sphere/Sphyl).
	static UE_API bool BuildVolumeFromPhysBody(
		FRelativeBodyVolumeShape& OutShape,
		const UPhysicsAsset* PhysAsset,
		FName BoneName,
		int32 ShapeIdx,
		bool bBoxAsEllipsoid = false);
	
	static UE_API bool BuildVolumeFromPhysShape(
		FRelativeBodyVolumeShape& OutShape,
		const FKShapeElem* ShapeElem,
		bool bBoxAsEllipsoid = false,
		const FTransform& RelativeTfm = FTransform::Identity);

	// Support point on a bone-space volume shape, in the given component-space direction.
	static UE_API FVector ComputeSupportPoint(
		const FTransform& BoneTransform,
		const FRelativeBodyVolumeShape& Shape,
		const FVector& Direction);

	// Closest surface points between two bone-space volume shapes (1-step approximation via center-to-center direction)
	// Returns the signed distance along that direction (positive = overlap, negative = gap).
	static UE_API double ComputeVolumeSurfacePoints(
		FVector& OutSurfaceA,
		FVector& OutSurfaceB,
		FVector& OutDirection,
		const FTransform& BoneTransformA,
		const FRelativeBodyVolumeShape& ShapeA,
		const FTransform& BoneTransformB,
		const FRelativeBodyVolumeShape& ShapeB);
	
	static UE_API double GetClosestPointsWithDelta(
		FVector& ClosestPointA, 
		FVector& ClosestPointB, 
		FVector& OutDeltaDir, 
		const FTransform& BoneTransformA,
		const FRelativeBodyVolumeShape& ShapeA,
		const FTransform& BoneTransformB,
		const FRelativeBodyVolumeShape& ShapeB);
	
	static UE_API double ComputeClosestFloorWeightedVolumes(
		double& OutDistOffset,
		FVector& OutWeightedPointA,
		FVector& OutWeightedFloor,
		const FTransform& SourceBoneTfmA,
		const FTransform& FloorTfm,
		TConstArrayView<FRelativeBodyVolumeShape> VolumesA,
		const double SmoothMinK,
		const double SourceScale,
		const double DistanceThreshold = UE_BIG_NUMBER);
	
	static UE_API double ComputeClosestPairWeightedVolumes(
		double& OutDistOffset,
		FVector& OutWeightedPointA,
		FVector& OutWeightedPointB,
		const FTransform& SourceBoneTfmA,
		const FTransform& SourceBoneTfmB,
		TConstArrayView<FRelativeBodyVolumeShape> VolumesA,
		TConstArrayView<FRelativeBodyVolumeShape> VolumesB,
		const double SmoothMinK,
		const double SourceScale,
		const double DistanceThreshold = UE_BIG_NUMBER);

	// Bone-local translation/rotation/oriented-scale of a volume shape — the volume-shape analogue of
	// FRelativeBodyPhysHelpers::GetBodyTranslation/GetBodyRotation/GetBodyOrientedScale, reading
	// already-authored shape data instead of querying a live physics asset.
	static UE_API FVector GetVolumeTranslation(const FRelativeBodyVolumeShape& Shape);
	static UE_API FQuat GetVolumeRotation(const FRelativeBodyVolumeShape& Shape);
	static UE_API FVector GetVolumeOrientedScale(const FRelativeBodyVolumeShape& Shape);
	static UE_API FTransform GetVolumePackedTransform(const FRelativeBodyVolumeShape& Shape);
	
	static UE_API ERelativeBodyVolumePairType GetRelativeBodyVolumePairType(
		bool &NeedInverse,
		const FRelativeBodyVolumeShape& ShapeElem1, 
		const FRelativeBodyVolumeShape& ShapeElem2);
	
private:
	static double GetClosestPointsWithDelta_SphereSphere(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Sphere1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Sphere2);
	static double GetClosestPointsWithDelta_SphereBox(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Sphere1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Box2);
	static double GetClosestPointsWithDelta_BoxBox(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Box1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Box2);
	static double GetClosestPointsWithDelta_SphereCapsule(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Sphere1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Capsule2);
	static double GetClosestPointsWithDelta_BoxCapsule(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Box1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Capsule2);
	static double GetClosestPointsWithDelta_CapsuleCapsule(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Capsule1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Capsule2);
	
	static double SegmentDistToAABB(
		const FVector& A1, const FVector& A2,
		const FVector& BoxMin, const FVector& BoxMax,
		FVector& OutSeg, FVector& OutBox);
};

#undef UE_API
