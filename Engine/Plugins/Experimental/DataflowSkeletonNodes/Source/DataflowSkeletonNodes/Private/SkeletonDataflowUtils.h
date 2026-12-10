// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class USkeletalMesh;
struct FReferenceSkeleton;

/** Small helpers shared by the skeleton Dataflow nodes. */
namespace DataflowSkeletonNodes
{
	/**
	 * Returns the index of the transform in CompSpace whose location is nearest Pos, or INDEX_NONE
	 * if CompSpace is empty or no distance is finite. OutDistSq, if given, receives the squared
	 * distance to that bone.
	 */
	int32 FindNearestBone(const FVector& Pos, TConstArrayView<FTransform> CompSpace,
		double* OutDistSq = nullptr);

	/** Same as above, but only the bone indices listed in Candidates are searched. */
	int32 FindNearestBone(const FVector& Pos, TConstArrayView<FTransform> CompSpace,
		TConstArrayView<int32> Candidates, double* OutDistSq = nullptr);

	/**
	 * Returns Desired when it is still free, otherwise the same name with its number bumped
	 * ("Bone" -> "Bone_2", "Bone_5" -> "Bone_6") until it is. The returned name is added to
	 * InOutEmitted, and OutRenameCount, if given, counts the renames.
	 * FReferenceSkeletonModifier::Add asserts on a duplicate, so every emitted bone name has
	 * to go through this.
	 */
	FName MakeUniqueBoneName(TSet<FName>& InOutEmitted, FName Desired, int32* OutRenameCount = nullptr);

	/**
	 * Gives Mesh a transient USkeleton built from its own reference skeleton. A mesh made with
	 * NewObject has none, and without one it cannot drive the ordinary animation path.
	 */
	void AssignTransientSkeleton(USkeletalMesh* Mesh);

	/**
	 * True when Skeleton carries virtual bones. An FDataflowSkeleton holds no USkeleton, so a
	 * node rebuilding one cannot put them back and should say so rather than drop them quietly.
	 */
	bool HasVirtualBones(const FReferenceSkeleton& Skeleton);
}
