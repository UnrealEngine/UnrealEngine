// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReRootSkeletonDataflowNode.h"

#include "AnimationRuntime.h"

FReRootSkeletonDataflowNode::FReRootSkeletonDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Skeleton);
	RegisterInputConnection(&NewRootBoneName);
	RegisterOutputConnection(&Skeleton, &Skeleton);
}

void FReRootSkeletonDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&Skeleton))
	{
		return;
	}

	const FDataflowSkeleton& In       = GetValue(Context, &Skeleton);
	const FReferenceSkeleton& InRef   = In.GetRefSkeleton();
	const TArray<FMeshBoneInfo>& InInfo = InRef.GetRawRefBoneInfo();
	const int32 NumBones = InRef.GetRawBoneNum();

	FDataflowSkeleton Output;
	if (NumBones == 0)
	{
		Context.Warning(TEXT("ReRootSkeleton: input skeleton is empty"), this, Out);
		SetValue(Context, MoveTemp(Output), &Skeleton);
		return;
	}

	TArray<FTransform> CompSpace;
	FAnimationRuntime::FillUpComponentSpaceTransforms(InRef, InRef.GetRawRefBonePose(), CompSpace);

	// Find the new root bone.
	int32 NewRootIdx = 0;  // input's current root as fallback
	const TCHAR* SelectionDesc = TEXT("(fallback to current root)");

	if (RootSelectionMethod == EReRootSkeletonMethod::CenterMostBone)
	{
		FVector Centroid = FVector::ZeroVector;
		for (int32 i = 0; i < NumBones; ++i)
		{
			Centroid += CompSpace[i].GetLocation();
		}
		Centroid /= FMath::Max(1, NumBones);

		// Height counts at 1/10 weight, so long necks or legs don't pull the pick onto a limb.
		constexpr float ZWeight = 0.1f;
		float MinDistSq = FLT_MAX;
		for (int32 i = 0; i < NumBones; ++i)
		{
			const FVector D = CompSpace[i].GetLocation() - Centroid;
			const float   DSq = D.X * D.X + D.Y * D.Y + (D.Z * ZWeight) * (D.Z * ZWeight);
			if (DSq < MinDistSq)
			{
				MinDistSq = DSq;
				NewRootIdx = i;
			}
		}
		SelectionDesc = TEXT("(nearest the middle)");
	}
	else // ByName
	{
		const FString& RootName = GetValue(Context, &NewRootBoneName);
		if (!RootName.IsEmpty())
		{
			bool bFound = false;
			for (int32 i = 0; i < NumBones; ++i)
			{
				if (InInfo[i].Name.ToString() == RootName)
				{
					NewRootIdx   = i;
					bFound       = true;
					SelectionDesc = TEXT("(by name)");
					break;
				}
			}
			if (!bFound)
			{
				Context.Warning(FString::Printf(TEXT("ReRootSkeleton: no bone is named '%s'. Names must match exactly, including upper and lower case. Keeping the current root '%s'."),
					*RootName, *InInfo[0].Name.ToString()), this, Out);
			}
		}
	}

	// Links between bones, ignoring which end is the parent.
	TArray<TArray<int32>> Adj;
	Adj.SetNum(NumBones);
	for (int32 i = 0; i < NumBones; ++i)
	{
		const int32 P = InInfo[i].ParentIndex;
		if (P != INDEX_NONE)
		{
			Adj[i].Add(P);
			Adj[P].Add(i);
		}
	}

	// Walk outward from the new root. Each bone's new parent is the bone the walk came from.
	TArray<int32> BFSOrder;
	TArray<int32> NewParentInput;  // new parent index per input bone (in INPUT indexing)
	TArray<bool>  bVisited;
	BFSOrder.Reserve(NumBones);
	NewParentInput.Init(INDEX_NONE, NumBones);
	bVisited.Init(false, NumBones);

	BFSOrder.Add(NewRootIdx);
	bVisited[NewRootIdx] = true;
	for (int32 QueueIdx = 0; QueueIdx < BFSOrder.Num(); ++QueueIdx)
	{
		const int32 B = BFSOrder[QueueIdx];
		for (const int32 Nb : Adj[B])
		{
			if (!bVisited[Nb])
			{
				bVisited[Nb]       = true;
				NewParentInput[Nb] = B;
				BFSOrder.Add(Nb);
			}
		}
	}

	// Build the output in walk order, so every parent comes before its children.
	{
		FReferenceSkeletonModifier Mod = Output.ModifySkeleton();

		TArray<int32> InputToOutput;
		InputToOutput.Init(INDEX_NONE, NumBones);

		for (int32 OutIdx = 0; OutIdx < BFSOrder.Num(); ++OutIdx)
		{
			const int32   InIdx = BFSOrder[OutIdx];
			FMeshBoneInfo Info  = InInfo[InIdx];

			// Rewire parent index into the new (output) index space.
			if (NewParentInput[InIdx] == INDEX_NONE)
			{
				Info.ParentIndex = INDEX_NONE;
			}
			else
			{
				Info.ParentIndex = InputToOutput[NewParentInput[InIdx]];
			}

			// Keep each bone where it was, relative to its new parent.
			FTransform Local;
			if (NewParentInput[InIdx] == INDEX_NONE)
			{
				Local = CompSpace[InIdx];
			}
			else
			{
				Local = CompSpace[InIdx].GetRelativeTransform(CompSpace[NewParentInput[InIdx]]);
			}

			Mod.Add(Info, Local);
			InputToOutput[InIdx] = OutIdx;
		}
	}

	Context.Info(FString::Printf(TEXT("ReRootSkeleton: %d bones; new root='%s' %s (was '%s'); BFS visited %d bones"),
		NumBones, *InInfo[NewRootIdx].Name.ToString(), SelectionDesc, *InInfo[0].Name.ToString(), BFSOrder.Num()), this, Out);

	if (BFSOrder.Num() < NumBones)
	{
		Context.Warning(FString::Printf(TEXT("ReRootSkeleton: input skeleton is disconnected - only %d/%d bones reachable from the new root. Unreachable bones were dropped."),
			BFSOrder.Num(), NumBones), this, Out);
	}

	SetValue(Context, MoveTemp(Output), &Skeleton);
}
