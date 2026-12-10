// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CombineLimbSkeletonsDataflowNode.h"

#include "AnimationRuntime.h"
#include "SkeletonDataflowUtils.h"

FCombineLimbSkeletonsDataflowNode::FCombineLimbSkeletonsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&LegsSkeleton);
	RegisterInputConnection(&LegsMedial);
	RegisterInputConnection(&TentaclesSkeleton);
	RegisterInputConnection(&TentaclesMedial);
	RegisterInputConnection(&MaxJointsPerLeg);
	RegisterInputConnection(&MaxJointsPerTentacle);
	RegisterInputConnection(&BodyAxisThreshold);
	RegisterInputConnection(&MaxEdgeLength);
	RegisterOutputConnection(&SkeletonOut, &LegsSkeleton);
}

namespace
{
	// Trim a chain (in-place) to TargetCount by repeatedly removing the interior
	// joint with smallest deflection (most collinear). Endpoints preserved.
	static void TrimChainCollinear(TArray<FVector>& Pos, TArray<FString>& Names, int32 TargetCount)
	{
		while (Pos.Num() > TargetCount && Pos.Num() > 2)
		{
			int32 SmallestIdx = INDEX_NONE;
			float SmallestDef = TNumericLimits<float>::Max();
			for (int32 k = 1; k < Pos.Num() - 1; ++k)
			{
				const FVector V1 = (Pos[k]     - Pos[k - 1]).GetSafeNormal();
				const FVector V2 = (Pos[k + 1] - Pos[k    ]).GetSafeNormal();
				const float Def = 1.f - static_cast<float>(FVector::DotProduct(V1, V2));
				if (Def < SmallestDef)
				{
					SmallestDef = Def;
					SmallestIdx = k;
				}
			}
			if (SmallestIdx == INDEX_NONE)
			{
				break;
			}
			Pos.RemoveAt(SmallestIdx);
			Names.RemoveAt(SmallestIdx);
		}
	}

	// Resample a chain to exactly TargetCount evenly-spaced joints along arc length.
	// Endpoints pinned to source. Interior joints get synthetic names derived from
	// the attachment bone's name so they stay unique across multiple chains.
	static void ResampleChain(TArray<FVector>& Pos, TArray<FString>& Names, int32 TargetCount)
	{
		if (Pos.Num() < 2 || TargetCount <= 0)
		{
			return;
		}
		if (TargetCount == 1)
		{
			Pos.SetNum(1);
			Names.SetNum(1);
			return;
		}

		TArray<float> ArcLen;
		ArcLen.Reserve(Pos.Num());
		ArcLen.Add(0.f);
		for (int32 k = 1; k < Pos.Num(); ++k)
		{
			ArcLen.Add(ArcLen.Last() + static_cast<float>(FVector::Dist(Pos[k - 1], Pos[k])));
		}
		const float TotalLen = ArcLen.Last();
		if (TotalLen < UE_SMALL_NUMBER)
		{
			return;
		}

		// Name new joints after the chain's first bone, so names stay unique across chains.
		const FString BaseName = Names[0];

		TArray<FVector>  NewPos;
		TArray<FString>  NewNames;
		NewPos.Reserve(TargetCount);
		NewNames.Reserve(TargetCount);
		for (int32 j = 0; j < TargetCount; ++j)
		{
			if (j == 0)
			{
				NewPos.Add(Pos[0]);
				NewNames.Add(Names[0]);
				continue;
			}
			if (j == TargetCount - 1)
			{
				NewPos.Add(Pos.Last());
				NewNames.Add(Names.Last());
				continue;
			}
			const float Target = (TotalLen * j) / (TargetCount - 1);
			int32 Seg = 0;
			while (Seg + 1 < ArcLen.Num() - 1 && ArcLen[Seg + 1] < Target)
			{
				++Seg;
			}
			const float SegLen = ArcLen[Seg + 1] - ArcLen[Seg];
			const float T = (SegLen > UE_SMALL_NUMBER) ? (Target - ArcLen[Seg]) / SegLen : 0.f;
			NewPos.Add(FMath::Lerp(Pos[Seg], Pos[Seg + 1], T));
			NewNames.Add(FString::Printf(TEXT("%s_%02d"), *BaseName, j));
		}
		Pos   = MoveTemp(NewPos);
		Names = MoveTemp(NewNames);
	}

	// Per-limb emit. Adds one limb mesh's bones to the in-progress output skeleton,
	// rooting every component at PelvisOutIdx.
	static void EmitLimb(
		const FReferenceSkeleton& Skel,
		const FDataflowMedialSkeleton& Medial,
		const FString& Prefix,
		ECombineSkeletonsConnectivity Mode,
		float BodyAxisThreshold,
		float MaxEdgeLength,
		int32 MaxJoints,
		int32 PelvisOutIdx,
		FReferenceSkeletonModifier& Mod,
		TArray<FTransform>& WorldTMs,
		TSet<FName>& EmittedNames)
	{
		const TArray<FMeshBoneInfo>& Info = Skel.GetRefBoneInfo();
		const int32 N = Skel.GetNum();
		if (N == 0)
		{
			return;
		}

		TArray<FTransform> Comp;
		FAnimationRuntime::FillUpComponentSpaceTransforms(Skel, Skel.GetRefBonePose(), Comp);

		// Adjacency from parent-child edges, with optional edge-length filter.
		TArray<TArray<int32>> Adj;
		Adj.SetNum(N);
		for (int32 i = 0; i < N; ++i)
		{
			const int32 P = Info[i].ParentIndex;
			if (P == INDEX_NONE)
			{
				continue;
			}
			if (Mode == ECombineSkeletonsConnectivity::ByAxisThreshold && MaxEdgeLength > 0.f)
			{
				if (FVector::Dist(Comp[i].GetLocation(), Comp[P].GetLocation()) > MaxEdgeLength)
				{
					continue;
				}
			}
			Adj[i].Add(P);
			Adj[P].Add(i);
		}

		// Components.
		TArray<int32> ComponentOf;
		ComponentOf.Init(INDEX_NONE, N);
		int32 NumComponents = 0;

		if (Mode == ECombineSkeletonsConnectivity::BySkeletonHierarchy)
		{
			using FNbrArray = UE::Geometry::MedialAxis::FMedialSkeleton::FNbrArray;
			const TArray<FSphere>&   Spheres   = Medial.Skeleton.Spheres;
			const TArray<FNbrArray>& Neighbors = Medial.Skeleton.ClusterNeighbors;
			const int32 NumClusters = Spheres.Num();

			if (NumClusters > 0 && Neighbors.Num() == NumClusters)
			{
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
						for (const int32 Nb : Neighbors[Q[qi]])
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
				for (int32 b = 0; b < N; ++b)
				{
					const FVector BP = Comp[b].GetLocation();
					int32 BestSphere = INDEX_NONE;
					double BestDSq = TNumericLimits<double>::Max();
					for (int32 s = 0; s < NumClusters; ++s)
					{
						const double D = FVector::DistSquared(BP, FVector(Spheres[s].Center));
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
				// No medial skeleton: use the limb skeleton's own parenting.
				for (int32 i = 0; i < N; ++i)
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
						for (const int32 Nb : Adj[Q[qi]])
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
		else // ByAxisThreshold
		{
			TArray<bool> bKept;
			bKept.Init(false, N);
			for (int32 i = 0; i < N; ++i)
			{
				bKept[i] = FMath::Abs(Comp[i].GetLocation().X) > BodyAxisThreshold;
			}
			for (int32 i = 0; i < N; ++i)
			{
				if (!bKept[i] || ComponentOf[i] != INDEX_NONE)
				{
					continue;
				}
				const int32 CompId = NumComponents++;
				TArray<int32> Q;
				Q.Add(i);
				ComponentOf[i] = CompId;
				for (int32 qi = 0; qi < Q.Num(); ++qi)
				{
					for (const int32 Nb : Adj[Q[qi]])
					{
						if (!bKept[Nb] || ComponentOf[Nb] != INDEX_NONE)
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
			return;
		}

		// Attachment per component = bone closest to pelvis (3D distance).
		const FVector PelvisPos = WorldTMs[PelvisOutIdx].GetLocation();
		TArray<int32> Attachments;
		Attachments.Init(INDEX_NONE, NumComponents);
		TArray<double> AttachmentDSq;
		AttachmentDSq.Init(TNumericLimits<double>::Max(), NumComponents);
		for (int32 b = 0; b < N; ++b)
		{
			const int32 CompId = ComponentOf[b];
			if (CompId == INDEX_NONE)
			{
				continue;
			}
			const double D = FVector::DistSquared(Comp[b].GetLocation(), PelvisPos);
			if (D < AttachmentDSq[CompId])
			{
				AttachmentDSq[CompId] = D;
				Attachments[CompId] = b;
			}
		}

		// Emit each component: BFS from attachment, then orphan-attach.
		TArray<int32> ToOutIdx;
		ToOutIdx.Init(INDEX_NONE, N);

		for (int32 CompId = 0; CompId < NumComponents; ++CompId)
		{
			const int32 Root = Attachments[CompId];
			if (Root == INDEX_NONE)
			{
				continue;
			}

			TArray<int32> Order;
			TArray<int32> ParentIdx;
			Order.Add(Root);
			ParentIdx.Add(INDEX_NONE);
			TSet<int32> Vis;
			Vis.Add(Root);
			for (int32 qi = 0; qi < Order.Num(); ++qi)
			{
				for (const int32 Nb : Adj[Order[qi]])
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
					ParentIdx.Add(Order[qi]);
				}
			}

			for (int32 b = 0; b < N; ++b)
			{
				if (ComponentOf[b] != CompId)
				{
					continue;
				}
				if (Vis.Contains(b))
				{
					continue;
				}
				int32 Best = INDEX_NONE;
				double BestDSq = TNumericLimits<double>::Max();
				const FVector BP = Comp[b].GetLocation();
				for (const int32 Placed : Order)
				{
					const double D = FVector::DistSquared(BP, Comp[Placed].GetLocation());
					if (D < BestDSq)
					{
						BestDSq = D;
						Best = Placed;
					}
				}
				Vis.Add(b);
				Order.Add(b);
				ParentIdx.Add(Best);
			}

			// Trim/resample path: only applies to linear chains (no branches).
			bool bIsLinearChain = (Order.Num() <= 1);
			if (Order.Num() > 1)
			{
				bIsLinearChain = true;
				for (int32 k = 1; k < Order.Num(); ++k)
				{
					if (ParentIdx[k] != Order[k - 1])
					{
						bIsLinearChain = false;
						break;
					}
				}
			}

			if (bIsLinearChain && MaxJoints > 0 && Order.Num() != MaxJoints)
			{
				TArray<FVector> ChainPos;
				TArray<FString> ChainNames;
				ChainPos.Reserve(Order.Num());
				ChainNames.Reserve(Order.Num());
				for (int32 k = 0; k < Order.Num(); ++k)
				{
					ChainPos.Add(Comp[Order[k]].GetLocation());
					ChainNames.Add(Info[Order[k]].Name.ToString());
				}

				if (ChainPos.Num() > MaxJoints)
				{
					TrimChainCollinear(ChainPos, ChainNames, MaxJoints);
				}
				else if (ChainPos.Num() < MaxJoints)
				{
					ResampleChain(ChainPos, ChainNames, MaxJoints);
				}

				int32 PrevOutIdx = PelvisOutIdx;
				for (int32 j = 0; j < ChainPos.Num(); ++j)
				{
					const FTransform ChildWorld(FQuat::Identity, ChainPos[j]);
					const FTransform ParentWorld = WorldTMs[PrevOutIdx];
					const FTransform Local = ChildWorld.GetRelativeTransform(ParentWorld);

					const FString NewName = Prefix.IsEmpty() ? ChainNames[j] : (Prefix + ChainNames[j]);

					FMeshBoneInfo NewInfo;
					NewInfo.Name        = DataflowSkeletonNodes::MakeUniqueBoneName(EmittedNames, FName(*NewName));
					NewInfo.ExportName  = NewInfo.Name.ToString();
					NewInfo.ParentIndex = PrevOutIdx;
					Mod.Add(NewInfo, Local);

					const int32 NewOutIdx = WorldTMs.Num();
					WorldTMs.Add(ChildWorld);
					PrevOutIdx = NewOutIdx;
				}
				continue;
			}

			for (int32 k = 0; k < Order.Num(); ++k)
			{
				const int32 BIdx       = Order[k];
				const int32 ParentBone = ParentIdx[k];

				// Limb root (no parent in the source): parent under the pelvis.
				const int32 ParentOutIdx = (ParentBone == INDEX_NONE)
					? PelvisOutIdx
					: ToOutIdx[ParentBone];

				const FTransform ParentWTM = WorldTMs[ParentOutIdx];
				const FTransform Local = Comp[BIdx].GetRelativeTransform(ParentWTM);

				const FString OldName = Info[BIdx].Name.ToString();
				const FString NewName = Prefix.IsEmpty() ? OldName : (Prefix + OldName);

				FMeshBoneInfo NewInfo;
				NewInfo.Name        = DataflowSkeletonNodes::MakeUniqueBoneName(EmittedNames, FName(*NewName));
				NewInfo.ExportName  = NewInfo.Name.ToString();
				NewInfo.ParentIndex = ParentOutIdx;
				Mod.Add(NewInfo, Local);

				const int32 NewOutIdx = WorldTMs.Num();
				WorldTMs.Add(Comp[BIdx]);
				ToOutIdx[BIdx] = NewOutIdx;
			}
		}
	}
}

void FCombineLimbSkeletonsDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const FDataflowSkeleton& LegsSkel        = GetValue(Context, &LegsSkeleton);
	const FDataflowMedialSkeleton& LegsMed   = GetValue(Context, &LegsMedial);
	const FDataflowSkeleton& TentsSkel       = GetValue(Context, &TentaclesSkeleton);
	const FDataflowMedialSkeleton& TentsMed  = GetValue(Context, &TentaclesMedial);
	const int32 LegJoints      = FMath::Max(0, GetValue(Context, &MaxJointsPerLeg));
	const int32 TentacleJoints = FMath::Max(0, GetValue(Context, &MaxJointsPerTentacle));
	const float AxisThreshold  = FMath::Max(0.f, GetValue(Context, &BodyAxisThreshold));
	const float MaxEdge        = FMath::Max(0.f, GetValue(Context, &MaxEdgeLength));

	const FReferenceSkeleton& LegsRef  = LegsSkel.GetRefSkeleton();
	const FReferenceSkeleton& TentsRef = TentsSkel.GetRefSkeleton();
	const int32 LegsNum  = LegsRef.GetNum();
	const int32 TentsNum = TentsRef.GetNum();

	FDataflowSkeleton Output;

	if (LegsNum == 0 && TentsNum == 0)
	{
		Context.Warning(TEXT("CombineLimbSkeletons: both limb skeletons are empty - emitting empty skeleton."), this, Out);
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}

	// Compute pelvis position from the legs skeleton centroid (or tentacles if no legs).
	const FReferenceSkeleton& CentroidRef = (LegsNum > 0) ? LegsRef : TentsRef;
	TArray<FTransform> CentroidComp;
	FAnimationRuntime::FillUpComponentSpaceTransforms(CentroidRef, CentroidRef.GetRefBonePose(), CentroidComp);
	FVector Centroid = FVector::ZeroVector;
	for (const FTransform& T : CentroidComp)
	{
		Centroid += T.GetLocation();
	}
	if (CentroidComp.Num() > 0)
	{
		Centroid /= static_cast<double>(CentroidComp.Num());
	}
	const FTransform PelvisWorld(FQuat::Identity, Centroid);

	Context.Info(FString::Printf(TEXT("CombineLimbSkeletons: pelvis '%s' at (%.2f, %.2f, %.2f); legs=%s, tentacles=%s."),
		*PelvisBoneName.ToString(), Centroid.X, Centroid.Y, Centroid.Z,
		(LegsNum  > 0) ? TEXT("set") : TEXT("empty"),
		(TentsNum > 0) ? TEXT("set") : TEXT("empty")), this, Out);

	// Emit pelvis at index 0 of the output skeleton, then both limb groups.
	TArray<FTransform> WorldTMs;
	{
		FReferenceSkeletonModifier Mod = Output.ModifySkeleton();

		// Shared across the pelvis and both limb groups, a resampled joint or a prefixed
		// source name can otherwise repeat one and Mod.Add asserts on a duplicate.
		TSet<FName> EmittedNames;

		const FMeshBoneInfo PelvisInfo(
			DataflowSkeletonNodes::MakeUniqueBoneName(EmittedNames, PelvisBoneName),
			PelvisBoneName.ToString(), INDEX_NONE);
		Mod.Add(PelvisInfo, PelvisWorld);
		WorldTMs.Add(PelvisWorld);
		const int32 PelvisOutIdx = 0;

		EmitLimb(LegsRef,  LegsMed,  LegsBonePrefix,       ConnectivityMode,
			AxisThreshold, MaxEdge, LegJoints,      PelvisOutIdx, Mod, WorldTMs, EmittedNames);
		EmitLimb(TentsRef, TentsMed, TentaclesBonePrefix,  ConnectivityMode,
			AxisThreshold, MaxEdge, TentacleJoints, PelvisOutIdx, Mod, WorldTMs, EmittedNames);
	}

	Context.Info(FString::Printf(TEXT("CombineLimbSkeletons: output skeleton has %d bones."), Output.GetRefSkeleton().GetNum()), this, Out);

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}
