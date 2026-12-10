// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CombineSkeletonsDataflowNode.h"

#include "AnimationRuntime.h"
#include "SkeletonDataflowUtils.h"

FCombineSkeletonsDataflowNode::FCombineSkeletonsDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&SkeletonA);
	RegisterInputConnection(&SkeletonB);
	RegisterInputConnection(&MedialSkeletonB);
	RegisterInputConnection(&BodyAxisThreshold);
	RegisterInputConnection(&MaxEdgeLength);
	RegisterInputConnection(&bPairLegsAcrossBodyAxis);
	RegisterOutputConnection(&SkeletonOut, &SkeletonA);
}

void FCombineSkeletonsDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const FDataflowSkeleton& InSkeletonA =
		GetValue(Context, &SkeletonA);
	const FDataflowSkeleton& InSkeletonB =
		GetValue(Context, &SkeletonB);
	const FDataflowMedialSkeleton& Medial =
		GetValue(Context, &MedialSkeletonB);
	const float AxisThreshold = FMath::Max(0.f, GetValue(Context, &BodyAxisThreshold));
	const float MaxEdge       = FMath::Max(0.f, GetValue(Context, &MaxEdgeLength));
	const bool  bPairLegs     = GetValue(Context, &bPairLegsAcrossBodyAxis);

	FDataflowSkeleton Output;

	// The modifier finishes the skeleton when it is destroyed, so it is reset before each SetValue.
	TOptional<FReferenceSkeletonModifier> ModifierScope;
	ModifierScope.Emplace(Output.ModifySkeleton());
	FReferenceSkeletonModifier& Mod = ModifierScope.GetValue();

	// Every emitted name goes through this, a prefixed B name can still land on an A name
	// and Mod.Add asserts on a duplicate.
	TSet<FName> EmittedNames;
	int32 RenameCount = 0;

	// Copy the body bones (A) as they are.
	TArray<FTransform> CompSpaceA;
	TArray<FTransform> WorldTMs;  // Component-space transform of each output bone
	int32 NumA = 0;
	{
		const FReferenceSkeleton&    SkelA = InSkeletonA.GetRefSkeleton();
		const TArray<FMeshBoneInfo>& InfoA = SkelA.GetRefBoneInfo();
		const TArray<FTransform>&    PoseA = SkelA.GetRefBonePose();
		NumA = SkelA.GetNum();
		FAnimationRuntime::FillUpComponentSpaceTransforms(SkelA, SkelA.GetRefBonePose(), CompSpaceA);
		WorldTMs.Reserve(NumA);
		for (int32 i = 0; i < NumA; ++i)
		{
			FMeshBoneInfo InfoCopy = InfoA[i];
			InfoCopy.Name       = DataflowSkeletonNodes::MakeUniqueBoneName(EmittedNames, InfoCopy.Name, &RenameCount);
			InfoCopy.ExportName = InfoCopy.Name.ToString();
			Mod.Add(InfoCopy, PoseA[i]);
			WorldTMs.Add(CompSpaceA[i]);
		}
	}

	// No body bones: nothing to attach the limbs to.
	if (NumA == 0)
	{
		if (InSkeletonB.GetRefSkeleton().GetNum() > 0)
		{
			Context.Warning(FString(TEXT("CombineSkeletons: Skeleton A is empty, so there is no body to attach Skeleton B's limbs to. Output is empty.")), this, Out);
		}
		ModifierScope.Reset();
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}

	// Links between limb bones (B), ignoring which end is the parent. An empty B gives A alone.
	const FReferenceSkeleton&    SkelB = InSkeletonB.GetRefSkeleton();
	const TArray<FMeshBoneInfo>& InfoB = SkelB.GetRefBoneInfo();
	const int32 NumB = SkelB.GetNum();
	TArray<FTransform> CompSpaceB;
	FAnimationRuntime::FillUpComponentSpaceTransforms(SkelB, SkelB.GetRefBonePose(), CompSpaceB);

	TArray<TArray<int32>> AdjB;
	AdjB.SetNum(NumB);
	for (int32 i = 0; i < NumB; ++i)
	{
		const int32 P = InfoB[i].ParentIndex;
		if (P == INDEX_NONE)
		{
			continue;
		}
		if (ConnectivityMode == ECombineSkeletonsConnectivity::ByAxisThreshold && MaxEdge > 0.f)
		{
			const float EdgeLen = FVector::Dist(
				CompSpaceB[i].GetLocation(), CompSpaceB[P].GetLocation());
			if (EdgeLen > MaxEdge)
			{
				continue;
			}
		}
		AdjB[i].Add(P);
		AdjB[P].Add(i);
	}

	// Sort the limb bones into limbs (ComponentOf = limb index per bone).
	TArray<int32> ComponentOf;
	ComponentOf.Init(INDEX_NONE, NumB);
	int32 NumComponents = 0;

	if (ConnectivityMode == ECombineSkeletonsConnectivity::BySkeletonHierarchy)
	{
		using FNbrArray = UE::Geometry::MedialAxis::FMedialSkeleton::FNbrArray;
		const TArray<FSphere>&   MedialSpheres   = Medial.Skeleton.Spheres;
		const TArray<FNbrArray>& MedialNeighbors = Medial.Skeleton.ClusterNeighbors;
		const int32 NumClusters = MedialSpheres.Num();

		if (NumClusters > 0 && MedialNeighbors.Num() == NumClusters)
		{
			// Each connected piece of the medial skeleton is one limb. A bone joins the limb of
			// its nearest medial sphere.
			TArray<int32> ClusterComp;
			ClusterComp.Init(INDEX_NONE, NumClusters);
			for (int32 i = 0; i < NumClusters; ++i)
			{
				if (ClusterComp[i] != INDEX_NONE)
				{
					continue;
				}
				const int32 CompId = NumComponents++;
				TArray<int32> Q;
				Q.Add(i);
				ClusterComp[i] = CompId;
				for (int32 qi = 0; qi < Q.Num(); ++qi)
				{
					for (const int32 Nb : MedialNeighbors[Q[qi]])
					{
						if (Nb < 0 || Nb >= NumClusters)
						{
							continue;
						}
						if (ClusterComp[Nb] != INDEX_NONE)
						{
							continue;
						}
						ClusterComp[Nb] = CompId;
						Q.Add(Nb);
					}
				}
			}

			// Assign each B bone to the component of its nearest medial sphere.
			for (int32 b = 0; b < NumB; ++b)
			{
				const FVector BonePos = CompSpaceB[b].GetLocation();
				int32 BestSphere = INDEX_NONE;
				double BestDSq = TNumericLimits<double>::Max();
				for (int32 s = 0; s < NumClusters; ++s)
				{
					const FVector SpherePos = FVector(MedialSpheres[s].Center);
					const double D = FVector::DistSquared(BonePos, SpherePos);
					if (D < BestDSq)
					{
						BestDSq = D;
						BestSphere = s;
					}
				}
				if (BestSphere != INDEX_NONE)
				{
					ComponentOf[b] = ClusterComp[BestSphere];
				}
			}
		}
		else
		{
			// No medial skeleton: each separate bone chain in B is one limb.
			for (int32 i = 0; i < NumB; ++i)
			{
				if (ComponentOf[i] != INDEX_NONE)
				{
					continue;
				}
				const int32 CompId = NumComponents++;
				TArray<int32> Q;
				Q.Add(i);
				ComponentOf[i] = CompId;
				for (int32 qi = 0; qi < Q.Num(); ++qi)
				{
					for (const int32 Nb : AdjB[Q[qi]])
					{
						if (ComponentOf[Nb] != INDEX_NONE)
						{
							continue;
						}
						ComponentOf[Nb] = CompId;
						Q.Add(Nb);
					}
				}
			}
		}
	}
	else  // ByAxisThreshold
	{
		TArray<bool> bIsKept;
		bIsKept.Init(false, NumB);
		for (int32 i = 0; i < NumB; ++i)
		{
			bIsKept[i] = (FMath::Abs(CompSpaceB[i].GetLocation().X) > AxisThreshold);
		}
		for (int32 i = 0; i < NumB; ++i)
		{
			if (!bIsKept[i] || ComponentOf[i] != INDEX_NONE)
			{
				continue;
			}
			const int32 CompId = NumComponents++;
			TArray<int32> Q;
			Q.Add(i);
			ComponentOf[i] = CompId;
			for (int32 qi = 0; qi < Q.Num(); ++qi)
			{
				for (const int32 Nb : AdjB[Q[qi]])
				{
					if (!bIsKept[Nb] || ComponentOf[Nb] != INDEX_NONE)
					{
						continue;
					}
					ComponentOf[Nb] = CompId;
					Q.Add(Nb);
				}
			}
		}
	}

	if (NumComponents == 0)
	{
		ModifierScope.Reset();
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}

	// Each limb attaches at its bone closest to the body.
	TArray<int32> Attachments;
	Attachments.Init(INDEX_NONE, NumComponents);
	TArray<double> AttachmentDSq;
	AttachmentDSq.Init(TNumericLimits<double>::Max(), NumComponents);
	for (int32 b = 0; b < NumB; ++b)
	{
		const int32 CompId = ComponentOf[b];
		if (CompId == INDEX_NONE)
		{
			continue;
		}
		double BestDSq = TNumericLimits<double>::Max();
		DataflowSkeletonNodes::FindNearestBone(CompSpaceB[b].GetLocation(), CompSpaceA, &BestDSq);
		if (BestDSq < AttachmentDSq[CompId])
		{
			AttachmentDSq[CompId] = BestDSq;
			Attachments[CompId] = b;
		}
	}

	// Choose the body bone for each limb. With pairing on, a +X and a -X leg at a similar place
	// along the body (closest pairs first) both use the body bone nearest their midpoint.
	// Other limbs use the body bone nearest their attach bone.
	TArray<int32> ComponentBodyBone;
	ComponentBodyBone.Init(INDEX_NONE, NumComponents);

	if (bPairLegs && CompSpaceA.Num() > 0)
	{
		TArray<int32> PositiveComps;
		TArray<int32> NegativeComps;
		for (int32 c = 0; c < NumComponents; ++c)
		{
			if (Attachments[c] == INDEX_NONE)
			{
				continue;
			}
			const float X = CompSpaceB[Attachments[c]].GetLocation().X;
			if (X > 0.f)
			{
				PositiveComps.Add(c);
			}
			else if (X < 0.f)
			{
				NegativeComps.Add(c);
			}
		}

		struct FCand
		{
			int32 PosC;
			int32 NegC;
			float Dist;
		};
		TArray<FCand> Cands;
		Cands.Reserve(PositiveComps.Num() * NegativeComps.Num());
		for (const int32 PosC : PositiveComps)
		{
			const FVector P = CompSpaceB[Attachments[PosC]].GetLocation();
			for (const int32 NegC : NegativeComps)
			{
				const FVector Q = CompSpaceB[Attachments[NegC]].GetLocation();
				const float DY = Q.Y - P.Y;
				const float DZ = Q.Z - P.Z;
				Cands.Add({PosC, NegC, FMath::Sqrt(DY * DY + DZ * DZ)});
			}
		}
		Cands.Sort([](const FCand& A, const FCand& B)
		{
			return A.Dist < B.Dist;
		});

		TSet<int32> Paired;
		for (const FCand& Cand : Cands)
		{
			if (Paired.Contains(Cand.PosC) || Paired.Contains(Cand.NegC))
			{
				continue;
			}
			const FVector P = CompSpaceB[Attachments[Cand.PosC]].GetLocation();
			const FVector Q = CompSpaceB[Attachments[Cand.NegC]].GetLocation();
			const int32 BodyBone = DataflowSkeletonNodes::FindNearestBone((P + Q) * 0.5f, CompSpaceA);
			ComponentBodyBone[Cand.PosC] = BodyBone;
			ComponentBodyBone[Cand.NegC] = BodyBone;
			Paired.Add(Cand.PosC);
			Paired.Add(Cand.NegC);
		}
	}
	for (int32 c = 0; c < NumComponents; ++c)
	{
		if (ComponentBodyBone[c] != INDEX_NONE)
		{
			continue;
		}
		if (Attachments[c] == INDEX_NONE)
		{
			continue;
		}
		ComponentBodyBone[c] = DataflowSkeletonNodes::FindNearestBone(CompSpaceB[Attachments[c]].GetLocation(), CompSpaceA);
	}

	// No body bone found (positions are not finite numbers): use the body root, since a second root is not allowed.
	for (int32 c = 0; c < NumComponents; ++c)
	{
		if (Attachments[c] != INDEX_NONE && ComponentBodyBone[c] == INDEX_NONE)
		{
			ComponentBodyBone[c] = 0;
		}
	}

	// Add each limb, walking outward from its attach bone along the limb's links.
	TArray<int32> BToOutIdx;
	BToOutIdx.Init(INDEX_NONE, NumB);

	for (int32 CompId = 0; CompId < NumComponents; ++CompId)
	{
		const int32 Root = Attachments[CompId];
		if (Root == INDEX_NONE)
		{
			continue;
		}

		TArray<int32> Order;
		TArray<int32> ParentBIdx;
		Order.Add(Root);
		ParentBIdx.Add(INDEX_NONE);
		TSet<int32> Vis;
		Vis.Add(Root);
		for (int32 qi = 0; qi < Order.Num(); ++qi)
		{
			for (const int32 Nb : AdjB[Order[qi]])
			{
				if (ComponentOf[Nb] != CompId)
				{
					continue;
				}
				if (Vis.Contains(Nb))
				{
					continue;
				}
				Vis.Add(Nb);
				Order.Add(Nb);
				ParentBIdx.Add(Order[qi]);
			}
		}

		// Limb bones the walk didn't reach hang from the nearest bone already placed in that limb.
		for (int32 b = 0; b < NumB; ++b)
		{
			if (ComponentOf[b] != CompId)
			{
				continue;
			}
			if (Vis.Contains(b))
			{
				continue;
			}
			const int32 Best = DataflowSkeletonNodes::FindNearestBone(CompSpaceB[b].GetLocation(), CompSpaceB, Order);
			Vis.Add(b);
			Order.Add(b);
			ParentBIdx.Add(Best);
		}

		for (int32 k = 0; k < Order.Num(); ++k)
		{
			const int32 BIdx       = Order[k];
			const int32 ParentBone = ParentBIdx[k];

			int32 ParentOutIdx;
			if (ParentBone == INDEX_NONE)
			{
				ParentOutIdx = ComponentBodyBone[CompId];
			}
			else
			{
				ParentOutIdx = BToOutIdx[ParentBone];
			}

			const FTransform ParentWTM = (ParentOutIdx == INDEX_NONE)
				? FTransform::Identity : WorldTMs[ParentOutIdx];
			const FTransform Local = CompSpaceB[BIdx].GetRelativeTransform(ParentWTM);

			const FString OldName = InfoB[BIdx].Name.ToString();
			const FString NewName = BonePrefixB.IsEmpty() ? OldName : (BonePrefixB + OldName);

			FMeshBoneInfo NewInfo;
			NewInfo.Name        = DataflowSkeletonNodes::MakeUniqueBoneName(EmittedNames, FName(*NewName), &RenameCount);
			NewInfo.ExportName  = NewInfo.Name.ToString();
			NewInfo.ParentIndex = ParentOutIdx;
			Mod.Add(NewInfo, Local);

			const int32 NewOutIdx = WorldTMs.Num();
			WorldTMs.Add(CompSpaceB[BIdx]);
			BToOutIdx[BIdx] = NewOutIdx;
		}
	}

	ModifierScope.Reset();
	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}
