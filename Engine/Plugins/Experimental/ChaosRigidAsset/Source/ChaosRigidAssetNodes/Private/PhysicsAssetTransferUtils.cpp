// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PhysicsAssetTransferUtils.h"

#include "ReferenceSkeleton.h"

namespace UE::Chaos::RigidAsset::Transfer
{
	FSkeletonPose::FSkeletonPose(const FReferenceSkeleton& InRefSkeleton)
		: RefSkeleton(InRefSkeleton)
		, Bounds(ForceInit)
	{
		const TArray<FTransform>& LocalTransforms = RefSkeleton.GetRawRefBonePose();
		const int32 NumBones = RefSkeleton.GetRawBoneNum();

		ComponentTransforms.SetNum(NumBones);
		Children.SetNum(NumBones);
		SubtreeSizes.Init(1, NumBones);

		// raw bones are sorted so that parents are always before their children
		for(int32 Bone = 0; Bone < NumBones; ++Bone)
		{
			const int32 Parent = RefSkeleton.GetRawParentIndex(Bone);
			if(Parent == INDEX_NONE)
			{
				ComponentTransforms[Bone] = LocalTransforms[Bone];
			}
			else
			{
				ComponentTransforms[Bone] = LocalTransforms[Bone] * ComponentTransforms[Parent];
				Children[Parent].Add(Bone);
			}
			Bounds += ComponentTransforms[Bone].GetTranslation();
		}

		for(int32 Bone = NumBones - 1; Bone >= 0; --Bone)
		{
			const int32 Parent = RefSkeleton.GetRawParentIndex(Bone);
			if(Parent != INDEX_NONE)
			{
				SubtreeSizes[Parent] += SubtreeSizes[Bone];
			}
		}
	}

	int32 FSkeletonPose::Num() const
	{
		return ComponentTransforms.Num();
	}

	int32 FSkeletonPose::FindBone(FName BoneName) const
	{
		return RefSkeleton.FindRawBoneIndex(BoneName);
	}

	FName FSkeletonPose::GetBoneName(int32 Bone) const
	{
		return RefSkeleton.GetRawRefBoneInfo()[Bone].Name;
	}

	int32 FSkeletonPose::GetParent(int32 Bone) const
	{
		return RefSkeleton.GetRawParentIndex(Bone);
	}

	const TArray<int32>& FSkeletonPose::GetChildren(int32 Bone) const
	{
		return Children[Bone];
	}

	const FTransform& FSkeletonPose::GetComponentTransform(int32 Bone) const
	{
		return ComponentTransforms[Bone];
	}

	FVector FSkeletonPose::GetPosition(int32 Bone) const
	{
		return ComponentTransforms[Bone].GetTranslation();
	}

	bool FSkeletonPose::IsAncestorOf(int32 Ancestor, int32 Bone) const
	{
		for(int32 Parent = GetParent(Bone); Parent != INDEX_NONE; Parent = GetParent(Parent))
		{
			if(Parent == Ancestor)
			{
				return true;
			}
		}
		return false;
	}

	int32 FSkeletonPose::GetPrimaryChild(int32 Bone) const
	{
		int32 PrimaryChild = INDEX_NONE;
		for(const int32 Child : Children[Bone])
		{
			if(PrimaryChild == INDEX_NONE || SubtreeSizes[Child] > SubtreeSizes[PrimaryChild])
			{
				PrimaryChild = Child;
			}
		}
		return PrimaryChild;
	}

	FVector FSkeletonPose::GetBoneDirection(int32 Bone) const
	{
		const int32 PrimaryChild = GetPrimaryChild(Bone);
		if(PrimaryChild != INDEX_NONE)
		{
			const FVector ToChild = GetPosition(PrimaryChild) - GetPosition(Bone);
			if(!ToChild.IsNearlyZero())
			{
				return ToChild.GetUnsafeNormal();
			}
		}

		const int32 Parent = GetParent(Bone);
		if(Parent != INDEX_NONE)
		{
			const FVector FromParent = GetPosition(Bone) - GetPosition(Parent);
			if(!FromParent.IsNearlyZero())
			{
				return FromParent.GetUnsafeNormal();
			}
		}

		// no usable neighbor, fallback to the bone own axis
		return ComponentTransforms[Bone].GetUnitAxis(EAxis::X);
	}

	double FSkeletonPose::GetBoneLength(int32 Bone) const
	{
		const int32 PrimaryChild = GetPrimaryChild(Bone);
		return (PrimaryChild != INDEX_NONE) ? FVector::Distance(GetPosition(PrimaryChild), GetPosition(Bone)) : 0.0;
	}

	double FSkeletonPose::GetSize() const
	{
		const double Size = Bounds.IsValid ? Bounds.GetSize().GetMax() : 0.0;
		return (Size > UE_KINDA_SMALL_NUMBER) ? Size : 1.0;
	}

	FVector FSkeletonPose::GetNormalizedPosition(int32 Bone) const
	{
		return (GetPosition(Bone) - Bounds.GetCenter()) / GetSize();
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////

	FBoneFrameTransfer::FBoneFrameTransfer(const FSkeletonPose& SourcePose, int32 SourceBone, const FSkeletonPose& TargetPose, int32 TargetBone, const FBoneScale& InScale, bool bInKeepLocal)
		: SourceBoneTransform(SourcePose.GetComponentTransform(SourceBone))
		, TargetBoneTransform(TargetPose.GetComponentTransform(TargetBone))
		, SourceDirection(SourcePose.GetBoneDirection(SourceBone))
		, Scale(InScale)
		, bKeepLocal(bInKeepLocal)
	{
		// bone scale is not supported, make sure it does not leak into the shapes
		SourceBoneTransform.SetScale3D(FVector::OneVector);
		TargetBoneTransform.SetScale3D(FVector::OneVector);

		SourceLocalDirection = SourceBoneTransform.InverseTransformVectorNoScale(SourceDirection);
		Swing = FQuat::FindBetweenNormals(SourceDirection, TargetPose.GetBoneDirection(TargetBone));
	}

	FVector FBoneFrameTransfer::ScaleOffset(const FVector& Offset, const FVector& Direction) const
	{
		const double Along = FVector::DotProduct(Offset, Direction);
		const FVector Across = Offset - Direction * Along;
		return Direction * (Along * Scale.Axial) + Across * Scale.Radial;
	}

	FTransform FBoneFrameTransfer::TransferTransform(const FTransform& SourceLocal) const
	{
		if(bKeepLocal)
		{
			return FTransform(SourceLocal.GetRotation(), ScaleOffset(SourceLocal.GetTranslation(), SourceLocalDirection));
		}

		const FTransform SourceComponent = SourceLocal * SourceBoneTransform;
		const FVector Offset = SourceComponent.GetTranslation() - SourceBoneTransform.GetTranslation();
		const FVector TargetPosition = TargetBoneTransform.GetTranslation() + Swing.RotateVector(ScaleOffset(Offset, SourceDirection));
		// the scale is dropped on purpose, see TransferTransform in the header
		const FTransform TargetComponent(Swing * SourceComponent.GetRotation(), TargetPosition);

		return TargetComponent.GetRelativeTransform(TargetBoneTransform);
	}

	FVector FBoneFrameTransfer::TransferPoint(const FVector& SourceLocalPoint) const
	{
		if(bKeepLocal)
		{
			return ScaleOffset(SourceLocalPoint, SourceLocalDirection);
		}

		const FVector Offset = SourceBoneTransform.TransformVectorNoScale(SourceLocalPoint);
		const FVector TargetPosition = TargetBoneTransform.GetTranslation() + Swing.RotateVector(ScaleOffset(Offset, SourceDirection));
		return TargetBoneTransform.InverseTransformPositionNoScale(TargetPosition);
	}

	double FBoneFrameTransfer::GetScaleAlong(const FVector& SourceLocalAxis) const
	{
		const FVector Axis = SourceLocalAxis.GetSafeNormal();
		if(Axis.IsZero())
		{
			return GetUniformScale();
		}
		return ScaleOffset(Axis, SourceLocalDirection).Size();
	}

	double FBoneFrameTransfer::GetUniformScale() const
	{
		return FMath::Pow(Scale.Axial * Scale.Radial * Scale.Radial, 1.0 / 3.0);
	}
}
