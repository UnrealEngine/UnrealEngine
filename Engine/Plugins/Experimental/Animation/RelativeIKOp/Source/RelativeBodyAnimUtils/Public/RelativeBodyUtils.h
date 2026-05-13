// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "UObject/ObjectPtr.h"
#include "UObject/NameTypes.h"

class UPhysicsAsset;
class USkeletalMesh;
struct FKShapeElem;
struct FReferenceSkeleton;

struct FRelativeBodyAnimUtils
{
	static FName FindParentBodyBoneName(const FName BoneName, const FReferenceSkeleton& RefSkeleton, const UPhysicsAsset* PhysicsAsset);
	static void GetRefGlobalPos(TArray<FTransform>& GlobalRefPose, const FReferenceSkeleton& RefSkeleton);

	static void BuildRefPoseSkinMatrices(TArray<FMatrix44f>& OutRefToPose, TObjectPtr<USkeletalMesh> SkeletalMeshAsset, int32 LODIndex, const TArray<FTransform>& RetargetGlobalPose);
};
