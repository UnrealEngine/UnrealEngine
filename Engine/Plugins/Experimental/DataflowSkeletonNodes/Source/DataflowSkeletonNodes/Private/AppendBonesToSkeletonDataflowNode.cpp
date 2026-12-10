// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AppendBonesToSkeletonDataflowNode.h"

#include "AnimationRuntime.h"
#include "SkeletonDataflowUtils.h"

FAppendBonesToSkeletonDataflowNode::FAppendBonesToSkeletonDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&BaseSkeleton);
	RegisterInputConnection(&BonesToAttach);
	RegisterOutputConnection(&SkeletonOut, &BaseSkeleton);
}

void FAppendBonesToSkeletonDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const FDataflowSkeleton& InBase   = GetValue(Context, &BaseSkeleton);
	const FDataflowSkeleton& InAttach = GetValue(Context, &BonesToAttach);

	FDataflowSkeleton Output;

	// Copy the base skeleton into the output.
	Output.Copy(InBase.GetRefSkeleton());

	const FReferenceSkeleton&    OutSkel = Output.GetRefSkeleton();
	const TArray<FMeshBoneInfo>& OutInfo = OutSkel.GetRawRefBoneInfo();
	const int32 NumOut = OutSkel.GetRawBoneNum();

	Context.Info(FString::Printf(TEXT("AppendBonesToSkeleton: copied %d base bones."), NumOut), this, Out);
	// An FDataflowSkeleton carries no USkeleton, so virtual bones cannot be rebuilt here.
	if (DataflowSkeletonNodes::HasVirtualBones(InBase.GetRefSkeleton()))
	{
		Context.Warning(TEXT("AppendBonesToSkeleton: the input skeleton has virtual bones, which this node cannot carry "
			"through - they are dropped from the output."), this, Out);
	}


	if (NumOut == 0)
	{
		Context.Warning(TEXT("AppendBonesToSkeleton: base skeleton has no bones - returning empty."), this, Out);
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

	Context.Info(FString::Printf(TEXT("AppendBonesToSkeleton: attaching %d bones."), NumAttach), this, Out);

	if (NumAttach == 0)
	{
		Context.Warning(TEXT("AppendBonesToSkeleton: BonesToAttach has 0 bones - returning base only."), this, Out);
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}

	// Track names already in the output for uniquification.
	TSet<FName> UsedNames;
	UsedNames.Reserve(NumOut + NumAttach);
	for (int32 i = 0; i < NumOut; ++i)
	{
		UsedNames.Add(OutInfo[i].Name);
	}

	// The modifier finishes the skeleton when it goes out of scope, so it must end before SetValue.
	{
		FReferenceSkeletonModifier Mod = Output.ModifySkeleton();

		// Output index of each attach bone, so kept parents can be found. INDEX_NONE = dropped.
		TArray<int32> AttachOldToOut;
		AttachOldToOut.Init(INDEX_NONE, NumAttach);
		int32 NextOutIdx = NumOut;

		for (int32 i = 0; i < NumAttach; ++i)
		{
			const int32   OldParent = AttachInfo[i].ParentIndex;
			const FVector AttachPos = AttachCompSpace[i].GetLocation();

			int32 ParentOutIdx = INDEX_NONE;
			switch (AttachMode)
			{
			case EAppendBonesAttachMode::RootFlat:
				ParentOutIdx = 0;
				break;

			case EAppendBonesAttachMode::PreserveHierarchyUnderRoot:
				if (OldParent == INDEX_NONE)
				{
					// Drop attach-side root bones; their direct children attach to base bone 0.
					continue;
				}
				if (AttachInfo[OldParent].ParentIndex == INDEX_NONE)
				{
					// Direct child of an attach-side root: parent to the base root.
					ParentOutIdx = 0;
				}
				else
				{
					// Deeper bone: keep its original parent.
					ParentOutIdx = AttachOldToOut[OldParent];
					if (ParentOutIdx == INDEX_NONE)
					{
						// Parents come before children, so this is only a guard.
						ParentOutIdx = 0;
					}
				}
				break;

			case EAppendBonesAttachMode::NearestBoneFlat:
			default:
				ParentOutIdx = FMath::Max(0, DataflowSkeletonNodes::FindNearestBone(AttachPos, OutCompSpace));
				break;
			}

			// World transform of the new parent (base bone, or an attach bone added above).
			FTransform ParentWTM;
			if (ParentOutIdx < NumOut)
			{
				ParentWTM = OutCompSpace[ParentOutIdx];
			}
			else
			{
				ParentWTM = AttachCompSpace[OldParent];
			}

			// Keep the bone's world position under its new parent.
			const FTransform LocalTM = AttachCompSpace[i].GetRelativeTransform(ParentWTM);

			// Uniquify name (prefix + original, with _2/_3 suffix on collision).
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
			AttachOldToOut[i] = NextOutIdx++;
		}

		Context.Info(FString::Printf(TEXT("AppendBonesToSkeleton: emitted %d bones total (%d base + %d of %d attach)."),
			NextOutIdx, NumOut, NextOutIdx - NumOut, NumAttach), this, Out);
	}

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}
