// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"
#include "PhysicsEngine/SkeletalBodySetup.h"

#define UE_API RELATIVEBODYANIMINFO_API

class UPhysicsAsset;
struct FKAggregateGeom;
struct FKShapeElem;
struct FKSphereElem;
struct FKBoxElem;
struct FKSphylElem;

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

struct FRelativeBodyPhysHelpers
{
	// AggregateGeom on the physics asset body for the named bone.
	// Returns nullptr if no body matches the bone.
	UE_API static const FKAggregateGeom* FindBodyAggGeom(
		const UPhysicsAsset* PhysAsset, 
		FName BoneName);
	
	// Shape element on the physics asset body for the named bone.
	// Returns nullptr if no body matches the bone (or the body has no element at ShapeIdx).
	UE_API static const FKShapeElem* FindBodyShape(
		const UPhysicsAsset* PhysAsset,
		FName BoneName,
		int32 ShapeIdx = 0);

	// Reference shape scale factor
	UE_API static FVector CalcReferenceShapeScale3D(const FKShapeElem* ShapeElem);

	// Convenience accessors. All take (PhysAsset, BoneName) and default ShapeIdx = 0.
	// Each returns Identity / zero / one when the shape lookup fails.
	UE_API static FTransform GetBodyTransform(
		const UPhysicsAsset* PhysAsset,
		FName BoneName,
		int32 ShapeIdx = 0);
	
	UE_API static FQuat GetBodyRotation(
		const UPhysicsAsset* PhysAsset,
		FName BoneName,
		int32 ShapeIdx = 0);
	
	UE_API static FVector GetBodyTranslation(
		const UPhysicsAsset* PhysAsset,
		FName BoneName,
		int32 ShapeIdx = 0);
	
	UE_API static FVector GetBodyOrientedScale(
		const UPhysicsAsset* PhysAsset,
		FName BoneName,
		int32 ShapeIdx = 0);
	
	UE_API static FTransform GetPackedTransform(const FKShapeElem* ShapeElem);
	
	UE_API static double CalcShapeMinRadius(const FKShapeElem* ShapeElem);
	UE_API static double CalcShapeAvgRadius(const FKShapeElem* ShapeElem);
};

/**
 * Helper static class providing physics body intersection delta functions
 */
struct FBodyIntersectUtils
{
public:
	UE_API static double CalcIntersectionPairDelta(FVector& GoalClosestPoint, FVector& TargetClosestPoint, const FTransform& GoalShapeTfm, const FKShapeElem* GoalShapeElem, const FTransform& TargetShapeTfm, const FKShapeElem* TargetShapeElem, FVector& OutDeltaDir);
	UE_API static double CalcIntersectionPairDelta(FVector& GoalClosestPoint, FVector& TargetClosestPoint, const FTransform& GoalShapeTfm, const FKShapeElem* GoalShapeElem, const FTransform& TargetShapeTfm, const FKAggregateGeom* TargetAggGeom, FVector& OutDeltaDir);
	UE_API static double CalcIntersectionPairDelta(FVector& GoalClosestPoint, FVector& TargetClosestPoint, const FTransform& GoalShapeTfm, const FKAggregateGeom* GoalAggGeom, const FTransform& TargetShapeTfm, const FKAggregateGeom* TargetAggGeom, FVector& OutDeltaDir);
private:
	static EBodyIntersectPairType CalcBodyIntersectPairType(const FKShapeElem* ShapeElem1, const FKShapeElem* ShapeElem2, bool &NeedInverse);
	
	static double CalcSphereSphereShapeDelta(FVector& OutDeltaDir, FVector& ClosestPoint1, FVector& ClosestPoint2, const FTransform& ShapeTfm1, const FKSphereElem* ShapeElem1, const FTransform& ShapeTfm2, const FKSphereElem* ShapeElem2);
	static double CalcSphereBoxShapeDelta(FVector& OutDeltaDir, FVector& ClosestPoint1, FVector& ClosestPoint2, const FTransform& ShapeTfm1, const FKSphereElem* ShapeElem1, const FTransform& ShapeTfm2, const FKBoxElem* ShapeElem2);
	static double CalcSphereCapsuleShapeDelta(FVector& OutDeltaDir, FVector& ClosestPoint1, FVector& ClosestPoint2, const FTransform& ShapeTfm1, const FKSphereElem* ShapeElem1, const FTransform& ShapeTfm2, const FKSphylElem* ShapeElem2);
	static double CalcBoxBoxShapeDelta(FVector& OutDeltaDir, FVector& ClosestPoint1, FVector& ClosestPoint2, const FTransform& ShapeTfm1, const FKBoxElem* ShapeElem1, const FTransform& ShapeTfm2, const FKBoxElem* ShapeElem2);
	static double CalcBoxCapsuleShapeDelta(FVector& OutDeltaDir, FVector& ClosestPoint1, FVector& ClosestPoint2, const FTransform& ShapeTfm1, const FKBoxElem* ShapeElem1, const FTransform& ShapeTfm2, const FKSphylElem* ShapeElem2);
	static double CalcCapsuleCapsuleShapeDelta(FVector& OutDeltaDir, FVector& ClosestPoint1, FVector& ClosestPoint2, const FTransform& ShapeTfm1, const FKSphylElem* ShapeElem1, const FTransform& ShapeTfm2, const FKSphylElem* ShapeElem2);

	static double SegmentDistToAABB(const FVector& A, const FVector& B, const FVector& BoxMin, const FVector& BoxMax, FVector& OutSeg, FVector& OutBox);
};

#undef UE_API