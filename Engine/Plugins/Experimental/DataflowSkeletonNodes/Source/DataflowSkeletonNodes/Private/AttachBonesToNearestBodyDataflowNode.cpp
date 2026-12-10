// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AttachBonesToNearestBodyDataflowNode.h"

#include "AnimationRuntime.h"
#include "SkeletonDataflowUtils.h"

FAttachBonesToNearestBodyDataflowNode::FAttachBonesToNearestBodyDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&BaseSkeleton);
	RegisterInputConnection(&BodySkeleton);
	RegisterInputConnection(&BonesToAttach);
	RegisterOutputConnection(&SkeletonOut, &BaseSkeleton);
}

void FAttachBonesToNearestBodyDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const FDataflowSkeleton& Base =
		GetValue(Context, &BaseSkeleton);
	const FDataflowSkeleton& InAttach =
		GetValue(Context, &BonesToAttach);

	// Start with a copy of the base skeleton.
	FDataflowSkeleton Output;
	Output.Copy(Base.GetRefSkeleton());

	const FReferenceSkeleton&    OutSkel = Output.GetRefSkeleton();
	const TArray<FMeshBoneInfo>& OutInfo = OutSkel.GetRawRefBoneInfo();
	const int32 NumOut = OutSkel.GetRawBoneNum();
	// An FDataflowSkeleton carries no USkeleton, so virtual bones cannot be rebuilt here.
	if (DataflowSkeletonNodes::HasVirtualBones(Base.GetRefSkeleton()))
	{
		Context.Warning(TEXT("AttachBonesToNearestBody: an input skeleton has virtual bones, which this node cannot carry "
			"through - they are dropped from the output."), this, Out);
	}


	// Nothing to attach to. (Adding the bones anyway would give the skeleton two roots.)
	if (NumOut == 0)
	{
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}

	TArray<FTransform> OutCompSpace;
	FAnimationRuntime::FillUpComponentSpaceTransforms(OutSkel, OutSkel.GetRawRefBonePose(), OutCompSpace);

	const FReferenceSkeleton&    AttachSkel = InAttach.GetRefSkeleton();
	const TArray<FMeshBoneInfo>& AttachInfo = AttachSkel.GetRawRefBoneInfo();
	const int32 NumAttach = AttachSkel.GetRawBoneNum();
	TArray<FTransform> AttachCompSpace;
	FAnimationRuntime::FillUpComponentSpaceTransforms(AttachSkel, AttachSkel.GetRawRefBonePose(), AttachCompSpace);

	// Choose the parent of each added bone.
	TArray<int32> AttachParentIdx;
	AttachParentIdx.Init(INDEX_NONE, NumAttach);

	if (ParentFilter == EAttachBonesParentFilter::BodySkeleton)
	{
		const FDataflowSkeleton& InBody =
			GetValue(Context, &BodySkeleton);
		const FReferenceSkeleton& BodySkel = InBody.GetRefSkeleton();
		const int32 NumBody = BodySkel.GetRawBoneNum();
		if (NumBody == 0)
		{
			SetValue(Context, MoveTemp(Output), &SkeletonOut);
			return;
		}
		TArray<FTransform> BodyCompSpace;
		FAnimationRuntime::FillUpComponentSpaceTransforms(BodySkel, BodySkel.GetRawRefBonePose(), BodyCompSpace);

		// Match each body bone to the nearest Base Skeleton bone by position, so names don't matter.
		TArray<int32> BodyToOutIdx;
		BodyToOutIdx.Init(INDEX_NONE, NumBody);
		for (int32 b = 0; b < NumBody; ++b)
		{
			BodyToOutIdx[b] = DataflowSkeletonNodes::FindNearestBone(BodyCompSpace[b].GetLocation(), OutCompSpace);
		}

		// Each added bone hangs from the Base Skeleton bone matched to its nearest body bone.
		for (int32 i = 0; i < NumAttach; ++i)
		{
			const int32 BestBody = DataflowSkeletonNodes::FindNearestBone(AttachCompSpace[i].GetLocation(), BodyCompSpace);
			if (BestBody != INDEX_NONE)
			{
				AttachParentIdx[i] = BodyToOutIdx[BestBody];
			}
		}
	}
	else
	{
		// Bones whose name starts with the prefix. Empty means every bone is used.
		TArray<int32> Candidates;
		if (!TargetNamePrefix.IsEmpty())
		{
			for (int32 i = 0; i < NumOut; ++i)
			{
				if (OutInfo[i].Name.ToString().StartsWith(TargetNamePrefix))
				{
					Candidates.Add(i);
				}
			}
			if (Candidates.IsEmpty())
			{
				Context.Warning(FString::Printf(TEXT("AttachBonesToNearestBody: no Base Skeleton bone name starts with '%s', so all %d bones are used."),
					*TargetNamePrefix, NumOut), this, Out);
			}
		}

		for (int32 i = 0; i < NumAttach; ++i)
		{
			const FVector Pos = AttachCompSpace[i].GetLocation();
			AttachParentIdx[i] = Candidates.IsEmpty()
				? DataflowSkeletonNodes::FindNearestBone(Pos, OutCompSpace)
				: DataflowSkeletonNodes::FindNearestBone(Pos, OutCompSpace, Candidates);
		}
	}

	// No parent found (positions are not finite numbers): use the root, since a second root is not allowed.
	int32 NumUnresolved = 0;
	for (int32& ParentIdx : AttachParentIdx)
	{
		if (ParentIdx == INDEX_NONE)
		{
			ParentIdx = 0;
			++NumUnresolved;
		}
	}
	if (NumUnresolved > 0)
	{
		Context.Warning(FString::Printf(TEXT("AttachBonesToNearestBody: %d bone(s) have invalid positions and were attached to the root bone '%s'."),
			NumUnresolved, *OutInfo[0].Name.ToString()), this, Out);
	}

	// Add each bone under its parent. Track the names in use, so a repeated name can get a number added.
	TSet<FName> UsedNames;
	UsedNames.Reserve(NumOut + NumAttach);
	for (int32 i = 0; i < NumOut; ++i)
	{
		UsedNames.Add(OutInfo[i].Name);
	}

	// The modifier finishes the skeleton when it goes out of scope, so it must end before SetValue.
	{
		FReferenceSkeletonModifier Mod = Output.ModifySkeleton();

		for (int32 i = 0; i < NumAttach; ++i)
		{
			const int32      ParentOutIdx = AttachParentIdx[i];
			const FTransform ParentWTM    = OutCompSpace[ParentOutIdx];

			// Keep the bone where it is, relative to its new parent.
			const FTransform LocalTM = AttachCompSpace[i].GetRelativeTransform(ParentWTM);

			// Names must be unique, so a repeated name gets _2, _3, ... added.
			const FString OldName  = AttachInfo[i].Name.ToString();
			FString       NewName  = BonePrefix.IsEmpty() ? OldName : (BonePrefix + OldName);
			FName         NewFName = FName(*NewName);
			if (UsedNames.Contains(NewFName))
			{
				const FString BaseName = NewName;
				int32 Suffix = 2;
				do
				{
					NewName  = FString::Printf(TEXT("%s_%d"), *BaseName, Suffix++);
					NewFName = FName(*NewName);
				} while (UsedNames.Contains(NewFName));
			}

			FMeshBoneInfo NewInfo;
			NewInfo.Name        = NewFName;
			NewInfo.ExportName  = NewName;
			NewInfo.ParentIndex = ParentOutIdx;
			Mod.Add(NewInfo, LocalTM);
			UsedNames.Add(NewFName);
		}
	}

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}

