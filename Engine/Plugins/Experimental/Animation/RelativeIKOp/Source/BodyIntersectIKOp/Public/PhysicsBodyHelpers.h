// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Vector.h"
#include "Math/Transform.h"

#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"

#define UE_API BODYINTERSECTIKOP_API


struct FKAggregateGeom;
struct FKShapeElem;
struct FKSphereElem;
struct FKBoxElem;
struct FKSphylElem;
class UPhysicsAsset;

enum class EBodyIntersectPairType : uint8 
{
	SphereSphere,
	SphereBox,
	BoxBox,
	SphereCapsule,
	BoxCapsule,
	CapsuleCapsule,
	
	Unknown
};

/**
 * Helper static class providing physics body intersection delta functions
 */
class FBodyIntersectUtils
{
public:
	static UE_API double CalcIntersectionPairDelta(const FTransform& GoalShapeTfm, const FKShapeElem* GoalShapeElem, const FTransform& TargetShapeTfm, const FKShapeElem* TargetShapeElem, FVector& OutDeltaDir);
	static UE_API double CalcIntersectionPairDelta(const FTransform& GoalShapeTfm, const FKShapeElem* GoalShapeElem, const FTransform& TargetShapeTfm, const FKAggregateGeom* TargetAggGeom, FVector& OutDeltaDir);
	static UE_API double CalcIntersectionPairDelta(const FTransform& GoalShapeTfm, const FKAggregateGeom* GoalAggGeom, const FTransform& TargetShapeTfm, const FKAggregateGeom* TargetAggGeom, FVector& OutDeltaDir);
private:
	static UE_API EBodyIntersectPairType CalcBodyIntersectPairType(const FKShapeElem* ShapeElem1, const FKShapeElem* ShapeElem2, bool &NeedInverse);
	
	static UE_API double CalcSphereSphereShapeDelta(FVector& OutDeltaDir, const FTransform& ShapeTfm1, const FKSphereElem* ShapeElem1, const FTransform& ShapeTfm2, const FKSphereElem* ShapeElem2);
	static UE_API double CalcSphereBoxShapeDelta(FVector& OutDeltaDir, const FTransform& ShapeTfm1, const FKSphereElem* ShapeElem1, const FTransform& ShapeTfm2, const FKBoxElem* ShapeElem2);
	static UE_API double CalcSphereCapsuleShapeDelta(FVector& OutDeltaDir, const FTransform& ShapeTfm1, const FKSphereElem* ShapeElem1, const FTransform& ShapeTfm2, const FKSphylElem* ShapeElem2);
	static UE_API double CalcBoxBoxShapeDelta(FVector& OutDeltaDir, const FTransform& ShapeTfm1, const FKBoxElem* ShapeElem1, const FTransform& ShapeTfm2, const FKBoxElem* ShapeElem2);
	static UE_API double CalcBoxCapsuleShapeDelta(FVector& OutDeltaDir, const FTransform& ShapeTfm1, const FKBoxElem* ShapeElem1, const FTransform& ShapeTfm2, const FKSphylElem* ShapeElem2);
	static UE_API double CalcCapsuleCapsuleShapeDelta(FVector& OutDeltaDir, const FTransform& ShapeTfm1, const FKSphylElem* ShapeElem1, const FTransform& ShapeTfm2, const FKSphylElem* ShapeElem2);

	static UE_API double SegmentDistToAABB(const FVector& A, const FVector& B, const FVector& BoxMin, const FVector& BoxMax, FVector& OutSeg, FVector& OutBox);
};

class FPhysShapeUtils
{
public:
	static UE_API double CalcShapeSmallRadius(const FKShapeElem* ShapeElem);
	static UE_API double CalcShapeAvgRadius(const FKShapeElem* ShapeElem);

	static UE_API const FKShapeElem* FindBodyShape(const UPhysicsAsset* PhysAsset, FName BoneName);
	static UE_API const FKAggregateGeom* FindBodyAggGeom(const UPhysicsAsset* PhysAsset, FName BoneName);
};

#undef UE_API
