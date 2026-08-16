// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Math/Transform.h"
#include "Math/Vector.h"

#include "RelativeBodyVolumeShape.h"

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
	static RELATIVEBODYANIMINFO_API bool BuildShapeFromPhysBody(
		FRelativeBodyVolumeShape& OutShape,
		const UPhysicsAsset* PhysAsset,
		FName BoneName,
		int32 ShapeIdx,
		bool bBoxAsEllipsoid = false);

	// Support point on a bone-space volume shape, in the given component-space direction.
	static RELATIVEBODYANIMINFO_API FVector ComputeSupportPoint(
		const FTransform& BoneTransform,
		const FRelativeBodyVolumeShape& Shape,
		const FVector& Direction);

	// Closest surface points between two bone-space volume shapes (1-step approximation via center-to-center direction)
	// Returns the signed distance along that direction (positive = overlap, negative = gap).
	static RELATIVEBODYANIMINFO_API double ComputeVolumeSurfacePoints(
		FVector& OutSurfaceA,
		FVector& OutSurfaceB,
		FVector& OutDirection,
		const FTransform& BoneTransformA,
		const FRelativeBodyVolumeShape& ShapeA,
		const FTransform& BoneTransformB,
		const FRelativeBodyVolumeShape& ShapeB);
	
	static RELATIVEBODYANIMINFO_API double GetClosestPointsWithDelta(
		FVector& ClosestPointA, 
		FVector& ClosestPointB, 
		FVector& OutDeltaDir, 
		const FTransform& BoneTransformA,
		const FRelativeBodyVolumeShape& ShapeA,
		const FTransform& BoneTransformB,
		const FRelativeBodyVolumeShape& ShapeB);

	// Bone-local translation/rotation/oriented-scale of a volume shape — the volume-shape analogue of
	// FRelativeBodyPhysHelpers::GetBodyTranslation/GetBodyRotation/GetBodyOrientedScale, reading
	// already-authored shape data instead of querying a live physics asset.
	static RELATIVEBODYANIMINFO_API FVector GetVolumeTranslation(const FRelativeBodyVolumeShape& Shape);
	static RELATIVEBODYANIMINFO_API FQuat GetVolumeRotation(const FRelativeBodyVolumeShape& Shape);
	static RELATIVEBODYANIMINFO_API FVector GetVolumeOrientedScale(const FRelativeBodyVolumeShape& Shape);
	
	static RELATIVEBODYANIMINFO_API ERelativeBodyVolumePairType GetRelativeBodyVolumePairType(
		bool &NeedInverse,
		const FRelativeBodyVolumeShape& ShapeElem1, 
		const FRelativeBodyVolumeShape& ShapeElem2);
	
private:
	static RELATIVEBODYANIMINFO_API double GetClosestPointsWithDelta_SphereSphere(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Shape1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Shape2);
	static RELATIVEBODYANIMINFO_API double GetClosestPointsWithDelta_SphereBox(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Shape1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Shape2);
	static RELATIVEBODYANIMINFO_API double GetClosestPointsWithDelta_BoxBox(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Shape1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Shape2);
	static RELATIVEBODYANIMINFO_API double GetClosestPointsWithDelta_SphereCapsule(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Shape1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Shape2);
	static RELATIVEBODYANIMINFO_API double GetClosestPointsWithDelta_BoxCapsule(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Shape1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Shape2);
	static RELATIVEBODYANIMINFO_API double GetClosestPointsWithDelta_CapsuleCapsule(
		FVector& ClosestPoint1,
		FVector& ClosestPoint2,
		FVector& OutDeltaDir,
		const FTransform& BoneTransform1,
		const FRelativeBodyVolumeShape& Shape1,
		const FTransform& BoneTransform2,
		const FRelativeBodyVolumeShape& Shape2);
	
	static RELATIVEBODYANIMINFO_API double SegmentDistToAABB(
		const FVector& A1, const FVector& A2,
		const FVector& BoxMin, const FVector& BoxMax,
		FVector& OutSeg, FVector& OutBox);
};
