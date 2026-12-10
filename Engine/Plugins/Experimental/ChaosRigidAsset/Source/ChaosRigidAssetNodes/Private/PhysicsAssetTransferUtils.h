// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Math/Box.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"

struct FReferenceSkeleton;

namespace UE::Chaos::RigidAsset::Transfer
{
	/**
	* Component space ref pose of a mesh skeleton
	* All indices are raw bone indices of the mesh reference skeleton
	*/
	class FSkeletonPose
	{
	public:

		explicit FSkeletonPose(const FReferenceSkeleton& InRefSkeleton);

		int32 Num() const;
		int32 FindBone(FName BoneName) const;
		FName GetBoneName(int32 Bone) const;
		int32 GetParent(int32 Bone) const;
		const TArray<int32>& GetChildren(int32 Bone) const;
		const FTransform& GetComponentTransform(int32 Bone) const;
		FVector GetPosition(int32 Bone) const;
		bool IsAncestorOf(int32 Ancestor, int32 Bone) const;

		/** Child with the largest sub hierarchy, the one the bone is pointing to */
		int32 GetPrimaryChild(int32 Bone) const;

		/** Component space direction from the bone to its primary child, or from its parent for leaf bones */
		FVector GetBoneDirection(int32 Bone) const;

		/** Distance to the primary child, 0 for leaf bones */
		double GetBoneLength(int32 Bone) const;

		/** Largest dimension of the bounds of all the bone positions */
		double GetSize() const;

		/** Position relative to the center of the skeleton bounds, divided by the skeleton size */
		FVector GetNormalizedPosition(int32 Bone) const;

	private:

		const FReferenceSkeleton& RefSkeleton;
		TArray<FTransform> ComponentTransforms;
		TArray<TArray<int32>> Children;
		TArray<int32> SubtreeSizes;
		FBox Bounds;
	};

	/** Scale applied along the bone direction (axial) and across it (radial) */
	struct FBoneScale
	{
		double Axial = 1.0;
		double Radial = 1.0;
	};

	/**
	* Move transforms and points expressed in a source bone space to a target bone space
	* In the default mode the ref pose component space orientation is kept, but swung so that the source bone direction lines up with the target bone direction,
	* this is what makes the transfer work between skeletons using different bone axis conventions (both skeletons need to face the same way though)
	* In local mode the bone space values are kept as is and only the scale is applied
	*/
	class FBoneFrameTransfer
	{
	public:

		FBoneFrameTransfer(const FSkeletonPose& SourcePose, int32 SourceBone, const FSkeletonPose& TargetPose, int32 TargetBone, const FBoneScale& InScale, bool bInKeepLocal);

		/**
		* Move a bone space transform from the source bone to the target bone, only rotation and translation are transferred
		* the result always has a unit scale: shape element and constraint frame transforms cannot carry a scale,
		* sizes are adapted separately with GetScaleAlong and convex vertices are baked with TransferPoint
		*/
		FTransform TransferTransform(const FTransform& SourceLocal) const;
		FVector TransferPoint(const FVector& SourceLocalPoint) const;

		/** Scale factor applied to a length measured along a source bone space axis */
		double GetScaleAlong(const FVector& SourceLocalAxis) const;

		/** Average scale factor, used for spheres */
		double GetUniformScale() const;

	private:

		FVector ScaleOffset(const FVector& Offset, const FVector& Direction) const;

		FTransform SourceBoneTransform;
		FTransform TargetBoneTransform;
		FQuat Swing = FQuat::Identity;
		FVector SourceDirection = FVector::XAxisVector;
		FVector SourceLocalDirection = FVector::XAxisVector;
		FBoneScale Scale;
		bool bKeepLocal = false;
	};
}
