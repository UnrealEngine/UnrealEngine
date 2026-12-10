// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InferSkeletonHierarchyDataflowNode.h"

#include "AnimationRuntime.h"

FInferSkeletonHierarchyDataflowNode::FInferSkeletonHierarchyDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&SkeletalMeshIn);
	RegisterInputConnection(&CentralityBias);
	RegisterInputConnection(&HubConnectionBias);
	RegisterOutputConnection(&SkeletonOut);
}

void FInferSkeletonHierarchyDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const TObjectPtr<USkeletalMesh>& Mesh = GetValue(Context, &SkeletalMeshIn);

	FDataflowSkeleton Output;
	if (!Mesh)
	{
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}

	const FReferenceSkeleton& RefSkel        = Mesh->GetRefSkeleton();
	const TArray<FMeshBoneInfo>& RefBoneInfo  = RefSkel.GetRawRefBoneInfo();
	const TArray<FTransform>& RefPose         = RefSkel.GetRawRefBonePose();
	const int32 NumBones                      = RefSkel.GetRawBoneNum();

	if (NumBones == 0)
	{
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}

	if (NumBones == 1)
	{
		// The modifier's destructor rebuilds the skeleton; it must run before Output is moved.
		{
			FReferenceSkeletonModifier Mod = Output.ModifySkeleton();
			Mod.Add(RefBoneInfo[0], RefPose[0]);
		}
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}

	// Step 1: Component-space transforms.
	TArray<FTransform> CompSpace;
	FAnimationRuntime::FillUpComponentSpaceTransforms(RefSkel, RefPose, CompSpace);

	TArray<FVector> Pos;
	Pos.SetNum(NumBones);
	for (int32 i = 0; i < NumBones; ++i)
	{
		Pos[i] = CompSpace[i].GetLocation();
	}

	// Step 2: Find the hub (root) bone. Blends "most neighbors nearby" with "nearest the
	// center" using Centrality Bias.
	const float Centrality = FMath::Clamp(GetValue(Context, &CentralityBias), 0.f, 1.f);
	FVector Centroid = FVector::ZeroVector;
	for (const FVector& P : Pos)
	{
		Centroid += P;
	}
	Centroid /= (float)NumBones;

	TArray<float> Proximity;
	Proximity.Init(0.f, NumBones);
	for (int32 i = 0; i < NumBones; ++i)
	{
		for (int32 j = 0; j < NumBones; ++j)
		{
			if (i != j)
			{
				Proximity[i] += 1.f / FMath::Max(FVector::Dist(Pos[i], Pos[j]), 1e-3f);
			}
		}
	}

	float MaxProx = 0.f;
	for (const float P : Proximity)
	{
		MaxProx = FMath::Max(MaxProx, P);
	}

	TArray<float> CentDist;
	CentDist.SetNum(NumBones);
	float MaxCentDist = 0.f;
	for (int32 i = 0; i < NumBones; ++i)
	{
		CentDist[i]  = FVector::Dist(Pos[i], Centroid);
		MaxCentDist  = FMath::Max(MaxCentDist, CentDist[i]);
	}

	int32 RootBone  = 0;
	float BestScore = -1.f;
	for (int32 i = 0; i < NumBones; ++i)
	{
		const float ProxNorm = (MaxProx     > 0.f) ? Proximity[i] / MaxProx           : 0.f;
		const float CenNorm  = (MaxCentDist > 0.f) ? 1.f - CentDist[i] / MaxCentDist : 1.f;
		const float Score    = FMath::Lerp(ProxNorm, CenNorm, Centrality);
		if (Score > BestScore)
		{
			BestScore = Score;
			RootBone = i;
		}
	}

	// Step 3: Grow the tree outward from the hub (Prim's minimum spanning tree). Each bone
	// connects to the nearest bone already in the tree. O(N^2), fine for skeleton sizes.
	const float HubBias = FMath::Clamp(GetValue(Context, &HubConnectionBias), 0.01f, 1.f);
	TArray<float> MinEdge;
	MinEdge.Init(TNumericLimits<float>::Max(), NumBones);
	TArray<int32> MSTParent;
	MSTParent.Init(INDEX_NONE, NumBones);
	TArray<bool> bInTree;
	bInTree.Init(false, NumBones);

	MinEdge[RootBone] = 0.f;

	for (int32 iter = 0; iter < NumBones; ++iter)
	{
		// Pick the non-tree bone with the shortest edge to the tree.
		int32 U = INDEX_NONE;
		float Best = TNumericLimits<float>::Max();
		for (int32 i = 0; i < NumBones; ++i)
		{
			if (!bInTree[i] && MinEdge[i] < Best)
			{
				Best = MinEdge[i];
				U = i;
			}
		}
		if (U == INDEX_NONE)
		{
			break;
		}
		bInTree[U] = true;

		// Relax edges from U to every non-tree bone.
		// Hub edges are scaled by HubBias squared (distances are squared) so limb roots
		// prefer the hub over each other.
		const float HubScale = (U == RootBone) ? FMath::Square(HubBias) : 1.f;
		for (int32 V = 0; V < NumBones; ++V)
		{
			if (bInTree[V])
			{
				continue;
			}
			const float D = FVector::DistSquared(Pos[U], Pos[V]) * HubScale;
			if (D < MinEdge[V])
			{
				MinEdge[V] = D;
				MSTParent[V] = U;
			}
		}
	}

	// Step 4: BFS from hub gives parent-before-child emit order.
	TArray<TArray<int32>> Children;
	Children.SetNum(NumBones);
	for (int32 i = 0; i < NumBones; ++i)
	{
		if (MSTParent[i] != INDEX_NONE)
		{
			Children[MSTParent[i]].Add(i);
		}
	}

	TArray<int32> BfsQ;
	BfsQ.Reserve(NumBones);
	BfsQ.Add(RootBone);
	for (int32 qi = 0; qi < BfsQ.Num(); ++qi)
	{
		BfsQ.Append(Children[BfsQ[qi]]);
	}

	// Step 5: Rebuild FDataflowSkeleton with new hierarchy, preserving bone names.
	TArray<int32> NewIndex;
	NewIndex.Init(INDEX_NONE, NumBones);
	for (int32 si = 0; si < BfsQ.Num(); ++si)
	{
		NewIndex[BfsQ[si]] = si;
	}

	{
		FReferenceSkeletonModifier Modifier = Output.ModifySkeleton();
		for (const int32 Bone : BfsQ)
		{
			const int32 P = MSTParent[Bone];
			const FTransform NewLocal = (P == INDEX_NONE)
				? CompSpace[Bone]
				: CompSpace[Bone].GetRelativeTransform(CompSpace[P]);

			FMeshBoneInfo BoneInfo  = RefBoneInfo[Bone];
			BoneInfo.ParentIndex    = (P == INDEX_NONE) ? INDEX_NONE : NewIndex[P];
			Modifier.Add(BoneInfo, NewLocal);
		}
	}

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}
