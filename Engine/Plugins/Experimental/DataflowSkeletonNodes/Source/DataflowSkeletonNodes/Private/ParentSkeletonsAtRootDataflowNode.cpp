// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ParentSkeletonsAtRootDataflowNode.h"

#include "AnimationRuntime.h"
#include "SkeletonDataflowUtils.h"

FParentSkeletonsAtRootDataflowNode::FParentSkeletonsAtRootDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&ParentSkeleton);
	RegisterInputConnection(&ChildSkeleton);
	RegisterInputConnection(&ParentBoneName);
	RegisterOutputConnection(&SkeletonOut, &ParentSkeleton);
}

void FParentSkeletonsAtRootDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const FDataflowSkeleton& InParent = GetValue(Context, &ParentSkeleton);
	const FDataflowSkeleton& InChild  = GetValue(Context, &ChildSkeleton);

	const FReferenceSkeleton& ParentRef = InParent.GetRefSkeleton();
	const FReferenceSkeleton& ChildRef  = InChild.GetRefSkeleton();

	const TArray<FMeshBoneInfo>& ParentInfo = ParentRef.GetRawRefBoneInfo();
	const TArray<FTransform>&    ParentPose = ParentRef.GetRawRefBonePose();
	const TArray<FMeshBoneInfo>& ChildInfo  = ChildRef.GetRawRefBoneInfo();
	const TArray<FTransform>&    ChildPose  = ChildRef.GetRawRefBonePose();

	const int32 ParentBoneCount = ParentRef.GetRawBoneNum();
	const int32 ChildBoneCount  = ChildRef.GetRawBoneNum();
	// An FDataflowSkeleton carries no USkeleton, so virtual bones cannot be rebuilt here.
	if (DataflowSkeletonNodes::HasVirtualBones(ParentRef))
	{
		Context.Warning(TEXT("ParentSkeletonsAtRoot: an input skeleton has virtual bones, which this node cannot carry "
			"through - they are dropped from the output."), this, Out);
	}


	FDataflowSkeleton Output;

	if (ParentBoneCount == 0 && ChildBoneCount == 0)
	{
		Context.Warning(TEXT("ParentSkeletonsAtRoot: both input skeletons are empty"), this, Out);
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}
	if (ParentBoneCount == 0)
	{
		Context.Warning(TEXT("ParentSkeletonsAtRoot: parent skeleton is empty; passing child through"), this, Out);
		Output.Copy(ChildRef);
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}

	// Find the bone to attach under. Default: the parent's root (index 0).
	const FString& AttachBoneName = GetValue(Context, &ParentBoneName);
	int32 AttachInputIdx = 0;
	if (!AttachBoneName.IsEmpty())
	{
		for (int32 i = 0; i < ParentBoneCount; ++i)
		{
			if (ParentInfo[i].Name.ToString() == AttachBoneName)
			{
				AttachInputIdx = i;
				break;
			}
		}
		if (AttachInputIdx == 0 && ParentInfo[0].Name.ToString() != AttachBoneName)
		{
			Context.Warning(FString::Printf(TEXT("ParentSkeletonsAtRoot: no bone is named '%s'; attaching under the root '%s'"),
				*AttachBoneName, *ParentInfo[0].Name.ToString()), this, Out);
		}
	}

	// Needed to keep the child root where it is under its new parent.
	TArray<FTransform> ParentComp;
	TArray<FTransform> ChildComp;
	FAnimationRuntime::FillUpComponentSpaceTransforms(ParentRef, ParentPose, ParentComp);
	FAnimationRuntime::FillUpComponentSpaceTransforms(ChildRef, ChildPose, ChildComp);

	// Bone names must be unique (FReferenceSkeletonModifier asserts otherwise), so a repeated
	// name gets a _2, _3, ... suffix. ChildBonePrefix is the clean way to avoid repeats.
	TSet<FName> EmittedNames;
	int32 RenameCount = 0;
	auto MakeUniqueName = [&EmittedNames, &RenameCount](FName Desired) -> FName
	{
		if (!EmittedNames.Contains(Desired))
		{
			EmittedNames.Add(Desired);
			return Desired;
		}
		const FString Base = Desired.ToString();
		FName Candidate;
		int32 Suffix = 2;
		do
		{
			Candidate = FName(*(Base + FString::Printf(TEXT("_%d"), Suffix++)));
		} while (EmittedNames.Contains(Candidate));
		++RenameCount;
		EmittedNames.Add(Candidate);
		return Candidate;
	};

	{
		FReferenceSkeletonModifier Mod = Output.ModifySkeleton();

		// Copy the parent bones as they are. Their indices do not change.
		for (int32 i = 0; i < ParentBoneCount; ++i)
		{
			FMeshBoneInfo Info = ParentInfo[i];
			Info.Name       = MakeUniqueName(Info.Name);
			Info.ExportName = Info.Name.ToString();
			// The parent skeleton can legitimately have more than one root.
			Mod.Add(Info, ParentPose[i], /*bAllowMultipleRoots=*/true);
		}

		// Append the child bones after them. The child root goes under the attach bone.
		for (int32 i = 0; i < ChildBoneCount; ++i)
		{
			FMeshBoneInfo Info = ChildInfo[i];
			if (!ChildBonePrefix.IsEmpty())
			{
				const FString NewName = ChildBonePrefix + Info.Name.ToString();
				Info.Name        = FName(*NewName);
				Info.ExportName  = NewName;
			}
			Info.Name       = MakeUniqueName(Info.Name);
			Info.ExportName = Info.Name.ToString();

			FTransform Local;
			if (Info.ParentIndex == INDEX_NONE)
			{
				Info.ParentIndex = AttachInputIdx;
				Local = ChildComp[i].GetRelativeTransform(ParentComp[AttachInputIdx]);
			}
			else
			{
				Info.ParentIndex += ParentBoneCount;
				Local = ChildPose[i];
			}
			Mod.Add(Info, Local);
		}
	}

	if (RenameCount > 0)
	{
		Context.Warning(FString::Printf(TEXT("ParentSkeletonsAtRoot: %d bone name(s) were already used and got a number added. Set Child Bone Prefix (for example 'child_') to avoid this."),
			RenameCount), this, Out);
	}

	Context.Info(FString::Printf(TEXT("ParentSkeletonsAtRoot: parent=%d bones + child=%d bones -> %d bones; attach under '%s'%s%s%s"),
		ParentBoneCount, ChildBoneCount, ParentBoneCount + ChildBoneCount,
		*ParentInfo[AttachInputIdx].Name.ToString(),
		ChildBonePrefix.IsEmpty() ? TEXT("") : TEXT(" (with prefix '"),
		ChildBonePrefix.IsEmpty() ? TEXT("") : *ChildBonePrefix,
		ChildBonePrefix.IsEmpty() ? TEXT("") : TEXT("')")), this, Out);

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}
