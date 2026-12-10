// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OrganizeTreeSkeletonBonesDataflowNode.h"

#include "AnimationRuntime.h"
#include "ReferenceSkeleton.h"
#include "SkeletonDataflowUtils.h"

FOrganizeTreeSkeletonBonesDataflowNode::FOrganizeTreeSkeletonBonesDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Skeleton);
	RegisterInputConnection(&RootBoneName);
	RegisterOutputConnection(&Skeleton, &Skeleton);
}

void FOrganizeTreeSkeletonBonesDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&Skeleton))
	{
		return;
	}

	const FDataflowSkeleton&     In      = GetValue(Context, &Skeleton);
	const FReferenceSkeleton&    OldRef  = In.GetRefSkeleton();
	const TArray<FMeshBoneInfo>& OldInfo = OldRef.GetRawRefBoneInfo();
	const TArray<FTransform>&    OldPose = OldRef.GetRawRefBonePose();
	const int32 N = OldRef.GetRawBoneNum();

	FDataflowSkeleton Output;
	if (N == 0)
	{
		Context.Warning(TEXT("OrganizeTreeSkeletonBones: input skeleton is empty."), this, Out);
		SetValue(Context, MoveTemp(Output), &Skeleton);
		return;
	}

	// Component-space transforms.
	TArray<FTransform> OldComp;
	FAnimationRuntime::FillUpComponentSpaceTransforms(OldRef, OldPose, OldComp);

	// Pick the root.
	const FName RootName = GetValue(Context, &RootBoneName);
	int32 RootOld = INDEX_NONE;
	if (RootName != NAME_None)
	{
		// FindBoneIndex searches the final bones, so it can hand back a virtual bone,
		// and we only ever index the raw ones here.
		RootOld = OldRef.FindBoneIndex(RootName);
		if (RootOld >= N)
		{
			Context.Warning(FString::Printf(TEXT("OrganizeTreeSkeletonBones: RootBoneName '%s' is a virtual bone, which cannot be used as a root - falling back to min-Z."),
				*RootName.ToString()), this, Out);
			RootOld = INDEX_NONE;
		}
		else if (RootOld == INDEX_NONE)
		{
			Context.Warning(FString::Printf(TEXT("OrganizeTreeSkeletonBones: RootBoneName '%s' not found in source skeleton - falling back to min-Z."),
				*RootName.ToString()), this, Out);
		}
	}
	if (RootOld == INDEX_NONE)
	{
		double MinZ = TNumericLimits<double>::Max();
		RootOld = 0;
		for (int32 i = 0; i < N; ++i)
		{
			const double Z = OldComp[i].GetLocation().Z;
			if (Z < MinZ)
			{
				MinZ = Z;
				RootOld = i;
			}
		}
		Context.Info(FString::Printf(TEXT("OrganizeTreeSkeletonBones: root='%s' (auto, min Z = %.3f)."),
			*OldInfo[RootOld].Name.ToString(), MinZ), this, Out);
	}
	else
	{
		Context.Info(FString::Printf(TEXT("OrganizeTreeSkeletonBones: root='%s' (user override)."),
			*OldInfo[RootOld].Name.ToString()), this, Out);
	}

	// Place bones in order of distance to the root; each bone's parent is the nearest bone
	// already placed. Placed bones are never farther from the root, so every edge points outward.
	const FVector RootPos = OldComp[RootOld].GetLocation();
	TArray<double> DistToRootSq;
	DistToRootSq.SetNumUninitialized(N);
	for (int32 i = 0; i < N; ++i)
	{
		DistToRootSq[i] = FVector::DistSquared(OldComp[i].GetLocation(), RootPos);
	}

	TArray<int32> OrderByRootDist;
	OrderByRootDist.Reserve(N);
	for (int32 i = 0; i < N; ++i)
	{
		OrderByRootDist.Add(i);
	}
	OrderByRootDist.Sort([&DistToRootSq](int32 A, int32 B)
	{
		return DistToRootSq[A] < DistToRootSq[B];
	});

	// The first bone in OrderByRootDist is the root (DistToRootSq[RootOld] == 0).
	// If RootOld isn't first (ties / floating-point), force it first.
	if (OrderByRootDist[0] != RootOld)
	{
		const int32 RootOrderIdx = OrderByRootDist.Find(RootOld);
		if (RootOrderIdx != INDEX_NONE)
		{
			OrderByRootDist.Swap(0, RootOrderIdx);
		}
	}

	TArray<int32> NewToOld;
	TArray<int32> NewParentsNew;  // each new idx -> its parent's new idx
	TArray<int32> OldToNew;
	OldToNew.Init(INDEX_NONE, N);

	OldToNew[RootOld] = 0;
	NewToOld.Add(RootOld);
	NewParentsNew.Add(INDEX_NONE);

	for (int32 Step = 1; Step < N; ++Step)
	{
		const int32   CurOld = OrderByRootDist[Step];
		const FVector CurPos = OldComp[CurOld].GetLocation();

		// Closest already-placed bone (all of NewToOld so far).
		int32 BestPlacedOld = DataflowSkeletonNodes::FindNearestBone(CurPos, OldComp, NewToOld);
		if (BestPlacedOld == INDEX_NONE)
		{
			BestPlacedOld = RootOld;
		}

		OldToNew[CurOld] = NewToOld.Num();
		NewToOld.Add(CurOld);
		NewParentsNew.Add(OldToNew[BestPlacedOld]);
	}

	// Emit the new skeleton in build order, so parents always precede children.
	{
		FReferenceSkeletonModifier Mod = Output.ModifySkeleton();
		for (int32 NewIdx = 0; NewIdx < NewToOld.Num(); ++NewIdx)
		{
			const int32 OldIdx       = NewToOld[NewIdx];
			const int32 ParentNewIdx = NewParentsNew[NewIdx];
			const int32 ParentOldIdx = (ParentNewIdx == INDEX_NONE) ? INDEX_NONE : NewToOld[ParentNewIdx];

			const FTransform ChildWorld  = OldComp[OldIdx];
			const FTransform ParentWorld = (ParentOldIdx == INDEX_NONE)
				? FTransform::Identity : OldComp[ParentOldIdx];
			const FTransform NewLocal    = ChildWorld.GetRelativeTransform(ParentWorld);

			FMeshBoneInfo NewInfo;
			NewInfo.Name        = OldInfo[OldIdx].Name;
			NewInfo.ExportName  = OldInfo[OldIdx].ExportName;
			NewInfo.ParentIndex = ParentNewIdx;
			Mod.Add(NewInfo, NewLocal);
		}
	}

	Context.Info(FString::Printf(TEXT("OrganizeTreeSkeletonBones: rebuilt %d-bone hierarchy from root '%s'."),
		NewToOld.Num(), *OldInfo[RootOld].Name.ToString()), this, Out);

	SetValue(Context, MoveTemp(Output), &Skeleton);
}
