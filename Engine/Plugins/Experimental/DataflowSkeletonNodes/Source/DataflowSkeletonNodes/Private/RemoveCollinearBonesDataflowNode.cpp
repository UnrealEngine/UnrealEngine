// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RemoveCollinearBonesDataflowNode.h"

#include "AnimationRuntime.h"

FRemoveCollinearBonesDataflowNode::FRemoveCollinearBonesDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Skeleton);
	RegisterInputConnection(&AngleThresholdDegrees);
	RegisterOutputConnection(&Skeleton, &Skeleton);
}

void FRemoveCollinearBonesDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&Skeleton))
	{
		return;
	}

	const FDataflowSkeleton& InSkeleton      = GetValue(Context, &Skeleton);
	const FReferenceSkeleton& RefSkel        = InSkeleton.GetRefSkeleton();
	const TArray<FMeshBoneInfo>& RefBoneInfo = RefSkel.GetRefBoneInfo();
	const int32 NumBones                     = RefSkel.GetNum();

	FDataflowSkeleton Output;

	if (NumBones == 0)
	{
		SetValue(Context, MoveTemp(Output), &Skeleton);
		return;
	}

	const float ThresholdRadians = FMath::DegreesToRadians(
		FMath::Clamp(GetValue(Context, &AngleThresholdDegrees), 0.f, 90.f));

	TArray<FTransform> CompSpace;
	FAnimationRuntime::FillUpComponentSpaceTransforms(RefSkel, RefSkel.GetRefBonePose(), CompSpace);

	// Mark bones for removal, pass after pass, until a pass removes nothing. Each pass measures
	// against the surviving bones only, so removing one bone can expose its neighbor.
	TArray<bool> bRemove;
	bRemove.Init(false, NumBones);

	TArray<int32> EffParent;
	TArray<int32> EffChildCount;
	TArray<int32> EffSingleChild;

	bool bAnyRemovedThisPass = true;
	while (bAnyRemovedThisPass)
	{
		bAnyRemovedThisPass = false;

		// Recompute effective parent for every active bone (walk up past removed ones).
		EffParent.Init(INDEX_NONE, NumBones);
		for (int32 i = 0; i < NumBones; ++i)
		{
			int32 AncestorIdx = RefBoneInfo[i].ParentIndex;
			while (AncestorIdx != INDEX_NONE && bRemove[AncestorIdx])
			{
				AncestorIdx = RefBoneInfo[AncestorIdx].ParentIndex;
			}
			EffParent[i] = AncestorIdx;
		}

		// Derive effective child counts and single-child pointers from effective parents.
		EffChildCount.Init(0, NumBones);
		EffSingleChild.Init(INDEX_NONE, NumBones);
		for (int32 i = 0; i < NumBones; ++i)
		{
			if (bRemove[i])
			{
				continue;
			}
			const int32 EP = EffParent[i];
			if (EP == INDEX_NONE)
			{
				continue;
			}
			EffChildCount[EP]++;
			EffSingleChild[EP] = (EffChildCount[EP] == 1) ? i : INDEX_NONE;
		}

		// Remove a bone when the chain bends by less than the threshold at it.
		for (int32 i = 0; i < NumBones; ++i)
		{
			if (bRemove[i])
			{
				continue;
			}

			const int32 EP = EffParent[i];
			const int32 EC = EffSingleChild[i];

			// Keep: root, leaves, and branching bones.
			if (EP == INDEX_NONE)
			{
				continue;
			}
			if (EC == INDEX_NONE)
			{
				continue;
			}

			const FVector Incoming = (CompSpace[i].GetLocation()
				- CompSpace[EP].GetLocation()).GetSafeNormal();
			const FVector Outgoing = (CompSpace[EC].GetLocation()
				- CompSpace[i].GetLocation()).GetSafeNormal();

			const float Angle = FMath::Acos(
				FMath::Clamp(FVector::DotProduct(Incoming, Outgoing), -1.f, 1.f));

			if (Angle < ThresholdRadians)
			{
				bRemove[i]          = true;
				bAnyRemovedThisPass = true;
			}
		}
	}

	// Map each kept bone to its index in the output.
	TArray<int32> NewIndex;
	NewIndex.Init(INDEX_NONE, NumBones);
	int32 NextIdx = 0;
	for (int32 i = 0; i < NumBones; ++i)
	{
		if (!bRemove[i])
		{
			NewIndex[i] = NextIdx++;
		}
	}

	// Rebuild the skeleton. Each kept bone keeps its position under its new parent.
	{
		FReferenceSkeletonModifier Modifier = Output.ModifySkeleton();
		for (int32 i = 0; i < NumBones; ++i)
		{
			if (bRemove[i])
			{
				continue;
			}

			const int32 EP = EffParent[i];

			FTransform NewLocal = (EP == INDEX_NONE)
				? CompSpace[i]
				: CompSpace[i].GetRelativeTransform(CompSpace[EP]);

			FMeshBoneInfo BoneInfo = RefBoneInfo[i];
			BoneInfo.ParentIndex   = (EP == INDEX_NONE) ? INDEX_NONE : NewIndex[EP];
			Modifier.Add(BoneInfo, NewLocal);
		}
	}

	SetValue(Context, MoveTemp(Output), &Skeleton);
}
