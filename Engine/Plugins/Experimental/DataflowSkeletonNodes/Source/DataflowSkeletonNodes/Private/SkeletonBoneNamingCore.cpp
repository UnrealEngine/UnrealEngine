// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletonBoneNamingCore.h"

#include "Dataflow/DataflowSkeleton.h"
#include "SkeletonDataflowUtils.h"

namespace DataflowSkeletonNodes
{
	namespace BoneNaming
	{
		bool FSkeletonGraph::Build(const FDataflowSkeleton& InSkeleton, int32 MinBones)
		{
			return BuildFromReferenceSkeleton(InSkeleton.GetRefSkeleton(), MinBones);
		}

		bool FSkeletonGraph::BuildFromReferenceSkeleton(const FReferenceSkeleton& RefSkel, int32 MinBones)
		{
			BoneInfo = &RefSkel.GetRefBoneInfo();
			RefPose  = &RefSkel.GetRefBonePose();
			NumBones = RefSkel.GetNum();

			if (NumBones < MinBones)
			{
				return false;
			}

			// Component-space transforms. Bones are stored parent-first, so a single forward
			// pass is enough.
			CompSpace.SetNum(NumBones);
			for (int32 i = 0; i < NumBones; ++i)
			{
				const int32 P = (*BoneInfo)[i].ParentIndex;
				CompSpace[i] = (P == INDEX_NONE) ? (*RefPose)[i] : (*RefPose)[i] * CompSpace[P];
			}

			Pos.SetNum(NumBones);
			for (int32 i = 0; i < NumBones; ++i)
			{
				Pos[i] = CompSpace[i].GetLocation();
			}

			// Directed children, undirected adjacency, skeleton root.
			Children.SetNum(NumBones);
			Adj.SetNum(NumBones);
			Root = 0;
			for (int32 i = 0; i < NumBones; ++i)
			{
				const int32 P = (*BoneInfo)[i].ParentIndex;
				if (P != INDEX_NONE)
				{
					Children[P].Add(i);
					Adj[i].Add(P);
					Adj[P].Add(i);
				}
				else
				{
					Root = i;
				}
			}

			return true;
		}

		int32 SubtreeSize(const FSkeletonGraph& Graph, int32 Root, int32 ExcludeBack)
		{
			TSet<int32> Vis;
			Vis.Add(ExcludeBack);
			Vis.Add(Root);
			TArray<int32> Q;
			Q.Add(Root);
			int32 Count = 1;
			for (int32 i = 0; i < Q.Num(); ++i)
			{
				for (const int32 Nb : Graph.Adj[Q[i]])
				{
					if (!Vis.Contains(Nb))
					{
						Vis.Add(Nb);
						++Count;
						Q.Add(Nb);
					}
				}
			}
			return Count;
		}

		int32 SubtreeDepth(const FSkeletonGraph& Graph, int32 Root, int32 ExcludeBack)
		{
			TSet<int32> Vis;
			Vis.Add(ExcludeBack);
			Vis.Add(Root);
			TArray<TPair<int32, int32>> Q;
			Q.Add({Root, 0});
			int32 MaxDepth = 0;
			for (int32 i = 0; i < Q.Num(); ++i)
			{
				const int32 B = Q[i].Key;
				const int32 D = Q[i].Value;
				MaxDepth = FMath::Max(MaxDepth, D);
				for (const int32 Nb : Graph.Adj[B])
				{
					if (!Vis.Contains(Nb))
					{
						Vis.Add(Nb);
						Q.Add({Nb, D + 1});
					}
				}
			}
			return MaxDepth;
		}

		int32 EffectiveDegree(const FSkeletonGraph& Graph, int32 Bone, int32 SpikeMaxBoneCount)
		{
			int32 Count = 0;
			for (const int32 Nb : Graph.Adj[Bone])
			{
				if (SubtreeSize(Graph, Nb, Bone) > SpikeMaxBoneCount)
				{
					++Count;
				}
			}
			return Count;
		}

		int32 FindBoneByName(const FSkeletonGraph& Graph, const FString& BoneName)
		{
			if (BoneName.IsEmpty())
			{
				return INDEX_NONE;
			}
			for (int32 i = 0; i < Graph.NumBones; ++i)
			{
				if (Graph.NameOf(i) == BoneName)
				{
					return i;
				}
			}
			return INDEX_NONE;
		}

		int32 CountDirectedSubtree(const FSkeletonGraph& Graph, int32 Start)
		{
			TArray<int32> Q;
			Q.Add(Start);
			int32 Count = 0;
			for (int32 i = 0; i < Q.Num(); ++i)
			{
				++Count;
				for (const int32 Child : Graph.Children[Q[i]])
				{
					Q.Add(Child);
				}
			}
			return Count;
		}

		int32 RootDepth(const FSkeletonGraph& Graph, int32 Bone)
		{
			int32 D = 0;
			for (int32 C = Bone; C != INDEX_NONE; C = Graph.Info(C).ParentIndex)
			{
				++D;
			}
			return D;
		}

		void FindTwoHubs(const FSkeletonGraph& Graph, int32 SpikeMaxBoneCount,
			int32& OutHub1, int32& OutHub2, int32* OutDeg1, int32* OutDeg2)
		{
			OutHub1 = Graph.Root;
			OutHub2 = INDEX_NONE;
			int32 Deg1 = 0;
			int32 Deg2 = 0;
			for (int32 i = 0; i < Graph.NumBones; ++i)
			{
				const int32 D = EffectiveDegree(Graph, i, SpikeMaxBoneCount);
				if (D > Deg1)
				{
					Deg2 = Deg1;
					OutHub2 = OutHub1;
					Deg1 = D;
					OutHub1 = i;
				}
				else if (D > Deg2)
				{
					Deg2 = D;
					OutHub2 = i;
				}
			}
			if (OutHub2 == INDEX_NONE)
			{
				OutHub2 = OutHub1;
			}
			if (OutDeg1)
			{
				*OutDeg1 = Deg1;
			}
			if (OutDeg2)
			{
				*OutDeg2 = Deg2;
			}
		}

		TArray<int32> BfsSpine(const FSkeletonGraph& Graph, int32 Hub1, int32 Hub2)
		{
			TArray<int32> SpineInput;

			TArray<int32> Pred;
			Pred.Init(INDEX_NONE, Graph.NumBones);
			TArray<bool> Vis;
			Vis.Init(false, Graph.NumBones);
			TArray<int32> Q;
			Q.Reserve(Graph.NumBones);
			Q.Add(Hub1);
			Vis[Hub1] = true;
			bool bFound = (Hub1 == Hub2);
			for (int32 qi = 0; qi < Q.Num() && !bFound; ++qi)
			{
				for (const int32 Nb : Graph.Adj[Q[qi]])
				{
					if (Vis[Nb])
					{
						continue;
					}
					Vis[Nb] = true;
					Pred[Nb] = Q[qi];
					Q.Add(Nb);
					if (Nb == Hub2)
					{
						bFound = true;
						break;
					}
				}
			}
			if (bFound && Hub1 != Hub2)
			{
				TArray<int32> Rev;
				for (int32 C = Hub2; C != INDEX_NONE; C = Pred[C])
				{
					Rev.Add(C);
					if (C == Hub1)
					{
						break;
					}
				}
				for (int32 i = 0, j = Rev.Num() - 1; i < j; ++i, --j)
				{
					Swap(Rev[i], Rev[j]);
				}
				SpineInput = MoveTemp(Rev);
			}
			if (SpineInput.Num() < 2)
			{
				SpineInput = { Hub1, Hub2 };
			}
			return SpineInput;
		}

		TArray<int32> WalkChain(const FSkeletonGraph& Graph, int32 Start, int32 From,
			int32* OutLinearLen, int32 RequiredGap, bool bAnatomicalBranchStop)
		{
			TArray<int32> Chain;
			int32 Cur = Start;
			int32 Prev = From;
			int32 LinearCount = 0;
			bool bExtended = false;
			while (Cur != INDEX_NONE)
			{
				Chain.Add(Cur);
				if (!bExtended)
				{
					++LinearCount;
				}
				TArray<int32> Cands;
				for (const int32 Nb : Graph.Adj[Cur])
				{
					if (Nb != Prev)
					{
						Cands.Add(Nb);
					}
				}
				if (Cands.IsEmpty())
				{
					break;
				}
				int32 Next = Cands[0];
				if (Cands.Num() > 1)
				{
					TArray<int32> Depths;
					Depths.Reserve(Cands.Num());
					for (const int32 C : Cands)
					{
						Depths.Add(SubtreeDepth(Graph, C, Cur));
					}

					// Anatomical branch stop (used when walking legs/wings post-classification):
					// a foot with toes or a wrist with multiple fingers is a real anatomical
					// branch point and the chain MUST end here so EmitSubtree on the tip can
					// emit each toe/finger separately with its input name. Without this rule
					// the deepest toe gets absorbed into the chain and the rest are orphaned.
					if (bAnatomicalBranchStop)
					{
						// 3+ candidates is unambiguous (feet typically have 3-5 toes).
						if (Cands.Num() >= 3)
						{
							break;
						}
						// 2 candidates where both have a non-trivial subtree (each is a 2+ bone
						// toe/finger) is also anatomical. Helper-vs-real-bone (one leaf + one
						// substantial chain) gets handled by the gap rule below - extension
						// through the substantial side is correct there.
						int32 NumDeep = 0;
						for (const int32 D : Depths)
						{
							if (D >= 1)
							{
								++NumDeep;
							}
						}
						if (NumDeep >= 2)
						{
							break;
						}
					}

					int32 BestDepth = -1;
					int32 SecondDepth = -1;
					for (int32 k = 0; k < Cands.Num(); ++k)
					{
						if (Depths[k] > BestDepth)
						{
							SecondDepth = BestDepth;
							BestDepth   = Depths[k];
							Next        = Cands[k];
						}
						else if (Depths[k] > SecondDepth)
						{
							SecondDepth = Depths[k];
						}
					}
					if (BestDepth - SecondDepth < RequiredGap)
					{
						break;
					}
					bExtended = true;
				}
				Prev = Cur;
				Cur = Next;
			}
			if (OutLinearLen)
			{
				*OutLinearLen = LinearCount;
			}
			return Chain;
		}

		/** Walks the branch that starts at First, moving away from From, and measures it from Hub. */
		static FBoneChain MakeBranch(const FSkeletonGraph& Graph, int32 Hub, int32 First, int32 From,
			const FVector& RawAxis, const FVector& DownVec)
		{
			FBoneChain B;
			B.FirstBone = First;
			int32 LinearLen = 0;
			B.Bones = WalkChain(Graph, First, From, &LinearLen);

			// Lateral extent is computed over the LINEAR portion only - bones added via the
			// deepest-subtree extension don't count. This way an ear absorbed into a neck
			// chain doesn't inflate the neck's lateral extent into foreleg territory, while
			// a leg whose chain extended past a helper still gets full extent from its
			// pre-helper bones.
			const int32 ExtentBoneCount = FMath::Min(LinearLen, B.Bones.Num());
			for (int32 i = 0; i < ExtentBoneCount; ++i)
			{
				const FVector D = Graph.Pos[B.Bones[i]] - Graph.Pos[Hub];
				const float   A = FVector::DotProduct(D, RawAxis);
				B.LateralExtent = FMath::Max(B.LateralExtent, (D - A * RawAxis).Size());
			}

			// Angle from world-down of the (hub -> chain tip) vector - captures the OVERALL
			// direction of the limb. First-segment direction was unreliable: a foreleg's
			// clavicle goes laterally before the chain angles down, so the first segment
			// angle from -Z is ~90 degrees and the limb gets misclassified as a wing or
			// neck. The tip vector reflects where the limb ENDS. Only the hubbed plan's legacy
			// angle classification reads this.
			const FVector TipDir = (Graph.Pos[B.Bones.Last()] - Graph.Pos[Hub]).GetSafeNormal();
			const float   CosTd  = FMath::Clamp(FVector::DotProduct(TipDir, DownVec), -1.f, 1.f);
			B.InitThetaDown      = FMath::RadiansToDegrees(FMath::Acos(CosTd));

			return B;
		}

		TArray<FBoneChain> ComputeBranches(const FSkeletonGraph& Graph, int32 Hub,
			const TSet<int32>& SpineSet, const FVector& RawAxis, const FVector& DownVec)
		{
			TArray<FBoneChain> Branches;
			for (const int32 Nb : Graph.Adj[Hub])
			{
				if (SpineSet.Contains(Nb))
				{
					continue;
				}
				Branches.Add(MakeBranch(Graph, Hub, Nb, Hub, RawAxis, DownVec));
			}
			Branches.Sort([](const FBoneChain& A, const FBoneChain& B)
			{
				return A.LateralExtent > B.LateralExtent;
			});
			return Branches;
		}

		TArray<FBoneChain> ComputeSplitHubBranches(const FSkeletonGraph& Graph, int32 Hub,
			int32 Junction, int32 Continuation, const TSet<int32>& SpineSet, int32 SpikeMaxBoneCount,
			const FVector& RawAxis, const FVector& DownVec)
		{
			TArray<FBoneChain> Branches;
			if (EffectiveDegree(Graph, Junction, SpikeMaxBoneCount) < 3)
			{
				return Branches;
			}
			for (const int32 Nb : Graph.Adj[Junction])
			{
				if (Nb == Hub || Nb == Continuation || SpineSet.Contains(Nb))
				{
					continue;
				}
				if (SubtreeSize(Graph, Nb, Junction) <= SpikeMaxBoneCount)
				{
					continue;
				}
				Branches.Add(MakeBranch(Graph, Hub, Nb, Junction, RawAxis, DownVec));
			}
			return Branches;
		}

		int32 NonLegTipDegree(const FSkeletonGraph& Graph, const TArray<FBoneChain>& Branches,
			int32 Hub, int32 MinBranchCount)
		{
			if (Branches.Num() <= MinBranchCount)
			{
				return 0;
			}
			const FBoneChain& NonLeg = Branches.Last();
			if (NonLeg.Bones.IsEmpty())
			{
				return 0;
			}
			const int32 Tip     = NonLeg.Bones.Last();
			const int32 PrevTip = NonLeg.Bones.Num() >= 2 ? NonLeg.Bones[NonLeg.Bones.Num() - 2] : Hub;
			int32 Count = 0;
			for (const int32 Nb : Graph.Adj[Tip])
			{
				if (Nb != PrevTip)
				{
					++Count;
				}
			}
			return Count;
		}

		void SortLR(const FSkeletonGraph& Graph, TArray<FBoneChain>& Branches,
			const FVector& HubPos, const FVector& LateralVec)
		{
			if (Branches.Num() < 2)
			{
				return;
			}
			const float L0 = FVector::DotProduct(Graph.Pos[Branches[0].FirstBone] - HubPos, LateralVec);
			const float L1 = FVector::DotProduct(Graph.Pos[Branches[1].FirstBone] - HubPos, LateralVec);
			if (L0 < L1)
			{
				Swap(Branches[0], Branches[1]);
			}
		}

		void TruncateAtHead(const FSkeletonGraph& Graph, FBoneChain& Chain, int32 Hub,
			const FString& HeadBoneOverride)
		{
			if (Chain.Bones.Num() < 2)
			{
				return;
			}

			// 1. Manual override by bone name.
			if (!HeadBoneOverride.IsEmpty())
			{
				for (int32 i = 0; i < Chain.Bones.Num(); ++i)
				{
					if (Graph.NameOf(Chain.Bones[i]) == HeadBoneOverride)
					{
						Chain.Bones.SetNum(i + 1);
						return;
					}
				}
				// Name didn't match - fall through to auto-detect.
			}

			// Per-bone signal: neighbors that are neither the previous nor the next chain bone.
			const TArray<int32>& Bones = Chain.Bones;
			auto OffChainDeg = [&Graph, &Bones, Hub](int32 i) -> int32
			{
				const int32 B     = Bones[i];
				const int32 PrevB = (i == 0) ? Hub : Bones[i - 1];
				const int32 NextB = (i + 1 < Bones.Num()) ? Bones[i + 1] : INDEX_NONE;
				int32 OffDeg = 0;
				for (const int32 Nb : Graph.Adj[B])
				{
					if (Nb != PrevB && Nb != NextB)
					{
						++OffDeg;
					}
				}
				return OffDeg;
			};

			float MaxZ = -FLT_MAX;
			float MinZ = FLT_MAX;
			for (const int32 B : Chain.Bones)
			{
				const float Z = Graph.CompSpace[B].GetLocation().Z;
				MaxZ = FMath::Max(MaxZ, Z);
				MinZ = FMath::Min(MinZ, Z);
			}
			const float ZRange     = FMath::Max(UE_KINDA_SMALL_NUMBER, MaxZ - MinZ);
			const float ZThreshold = MaxZ - 0.10f * ZRange;  // top 10% of the chain's Z range

			// 2. Earliest bone with off-chain >= 1 AND Z near the peak.
			for (int32 i = 0; i < Chain.Bones.Num(); ++i)
			{
				if (OffChainDeg(i) >= 1 && Graph.CompSpace[Chain.Bones[i]].GetLocation().Z >= ZThreshold)
				{
					Chain.Bones.SetNum(i + 1);
					return;
				}
			}

			// 3. Fallback: bone with highest Z.
			int32 BestIdx = Chain.Bones.Num() - 1;
			float BestZ   = -FLT_MAX;
			for (int32 i = 0; i < Chain.Bones.Num(); ++i)
			{
				const float Z = Graph.CompSpace[Chain.Bones[i]].GetLocation().Z;
				if (Z > BestZ)
				{
					BestZ = Z;
					BestIdx = i;
				}
			}
			Chain.Bones.SetNum(BestIdx + 1);
		}

		void GetSkeletonZRange(const FSkeletonGraph& Graph, float& OutMinZ, float& OutSpan)
		{
			float MinZ = FLT_MAX;
			float MaxZ = -FLT_MAX;
			for (int32 Index = 0; Index < Graph.NumBones; ++Index)
			{
				const float Z = static_cast<float>(Graph.Pos[Index].Z);
				MinZ = FMath::Min(MinZ, Z);
				MaxZ = FMath::Max(MaxZ, Z);
			}
			OutMinZ = (MinZ == FLT_MAX) ? 0.f : MinZ;
			OutSpan = FMath::Max(MaxZ - OutMinZ, UE_KINDA_SMALL_NUMBER);
		}

		void ClassifyHubBranches(const FSkeletonGraph& Graph, const TArray<FBoneChain>& Branches,
			const FVector& HubPos, const FVector& LateralVec,
			float BodyLength, float MinZ, float ZSpan, float MidlineLateralFraction,
			TArray<FBranchMetrics>& OutMidline,
			TArray<TPair<FBranchMetrics, FBranchMetrics>>& OutPairs,
			TArray<FBranchMetrics>& OutUnpaired)
		{
			OutMidline.Reset();
			OutPairs.Reset();
			OutUnpaired.Reset();

			const float SafeBodyLength = FMath::Max(BodyLength, UE_KINDA_SMALL_NUMBER);
			const float SafeZSpan      = FMath::Max(ZSpan, UE_KINDA_SMALL_NUMBER);

			TArray<FBranchMetrics> LeftSide;
			TArray<FBranchMetrics> RightSide;

			for (int32 Index = 0; Index < Branches.Num(); ++Index)
			{
				const FBoneChain& Branch = Branches[Index];
				if (Branch.Bones.IsEmpty() || Branch.FirstBone == INDEX_NONE)
				{
					continue;
				}

				FBranchMetrics Metrics;
				Metrics.Branch = Index;
				Metrics.SignedLateral = static_cast<float>(
					FVector::DotProduct(Graph.Pos[Branch.FirstBone] - HubPos, LateralVec)) / SafeBodyLength;
				Metrics.TipHeight = (static_cast<float>(Graph.Pos[Branch.Bones.Last()].Z) - MinZ) / SafeZSpan;
				Metrics.ChainLength = Branch.Bones.Num();

				if (FMath::Abs(Metrics.SignedLateral) < MidlineLateralFraction)
				{
					OutMidline.Add(Metrics);
				}
				else if (Metrics.SignedLateral > 0.f)
				{
					LeftSide.Add(Metrics);
				}
				else
				{
					RightSide.Add(Metrics);
				}
			}

			// Rank within each side, then pair index-by-index. See the header for why this is a
			// ranking rather than a magnitude match.
			LeftSide.Sort([](const FBranchMetrics& A, const FBranchMetrics& B)
			{
				return FMath::Abs(A.SignedLateral) > FMath::Abs(B.SignedLateral);
			});
			RightSide.Sort([](const FBranchMetrics& A, const FBranchMetrics& B)
			{
				return FMath::Abs(A.SignedLateral) > FMath::Abs(B.SignedLateral);
			});

			const int32 NumPairs = FMath::Min(LeftSide.Num(), RightSide.Num());
			OutPairs.Reserve(NumPairs);
			for (int32 Index = 0; Index < NumPairs; ++Index)
			{
				OutPairs.Add({ LeftSide[Index], RightSide[Index] });
			}
			for (int32 Index = NumPairs; Index < LeftSide.Num(); ++Index)
			{
				OutUnpaired.Add(LeftSide[Index]);
			}
			for (int32 Index = NumPairs; Index < RightSide.Num(); ++Index)
			{
				OutUnpaired.Add(RightSide[Index]);
			}
		}

		int32 FindTipHeightSplit(const TArray<TPair<FBranchMetrics, FBranchMetrics>>& SortedPairs,
			float MinGap)
		{
			if (SortedPairs.Num() < 2)
			{
				return INDEX_NONE;
			}

			int32 BestIndex = INDEX_NONE;
			float BestGap   = 0.f;
			for (int32 Index = 1; Index < SortedPairs.Num(); ++Index)
			{
				const float Gap = PairTipHeight(SortedPairs[Index]) - PairTipHeight(SortedPairs[Index - 1]);
				if (Gap > BestGap)
				{
					BestGap = Gap;
					BestIndex = Index;
				}
			}

			return (BestGap >= MinGap) ? BestIndex : INDEX_NONE;
		}

		void GetChainArcFractions(const FSkeletonGraph& Graph, const TArray<int32>& Chain,
			TArray<float>& OutFractions)
		{
			OutFractions.Reset();
			const int32 Count = Chain.Num();
			if (Count == 0)
			{
				return;
			}
			OutFractions.Reserve(Count);
			if (Count == 1)
			{
				OutFractions.Add(0.f);
				return;
			}

			TArray<float> ArcLen;
			ArcLen.SetNum(Count);
			ArcLen[0] = 0.f;
			for (int32 i = 1; i < Count; ++i)
			{
				ArcLen[i] = ArcLen[i - 1] + static_cast<float>(FVector::Dist(
					Graph.CompSpace[Chain[i]].GetLocation(),
					Graph.CompSpace[Chain[i - 1]].GetLocation()));
			}
			const float Total = ArcLen.Last();
			if (Total < UE_KINDA_SMALL_NUMBER)
			{
				// Degenerate chain: spread evenly rather than divide by zero.
				for (int32 i = 0; i < Count; ++i)
				{
					OutFractions.Add(static_cast<float>(i) / static_cast<float>(Count - 1));
				}
				return;
			}
			for (int32 i = 0; i < Count; ++i)
			{
				OutFractions.Add(ArcLen[i] / Total);
			}
		}

		TArray<FTransform> SampleChainAtFractions(const FSkeletonGraph& Graph,
			const TArray<int32>& Chain, const TArray<float>& Fractions)
		{
			TArray<FTransform> Out;
			if (Chain.IsEmpty() || Fractions.IsEmpty())
			{
				return Out;
			}
			Out.Reserve(Fractions.Num());

			if (Chain.Num() == 1)
			{
				for (int32 i = 0; i < Fractions.Num(); ++i)
				{
					Out.Add(Graph.CompSpace[Chain[0]]);
				}
				return Out;
			}

			TArray<float> ArcLen;
			ArcLen.SetNum(Chain.Num());
			ArcLen[0] = 0.f;
			for (int32 i = 1; i < Chain.Num(); ++i)
			{
				ArcLen[i] = ArcLen[i - 1] + static_cast<float>(FVector::Dist(
					Graph.CompSpace[Chain[i]].GetLocation(),
					Graph.CompSpace[Chain[i - 1]].GetLocation()));
			}
			const float Total = ArcLen.Last();

			for (int32 f = 0; f < Fractions.Num(); ++f)
			{
				const float Frac = FMath::Clamp(Fractions[f], 0.f, 1.f);

				// Pin the ends exactly so the chain's extremities are never approximated.
				if (Frac <= 0.f || Total < UE_KINDA_SMALL_NUMBER)
				{
					Out.Add(Graph.CompSpace[Chain[0]]);
					continue;
				}
				if (Frac >= 1.f)
				{
					Out.Add(Graph.CompSpace[Chain.Last()]);
					continue;
				}

				const float Target = Frac * Total;
				int32 Seg = 0;
				while (Seg < Chain.Num() - 2 && ArcLen[Seg + 1] < Target)
				{
					++Seg;
				}
				const float SegLen = ArcLen[Seg + 1] - ArcLen[Seg];
				const float Alpha  = (SegLen > UE_KINDA_SMALL_NUMBER)
					? (Target - ArcLen[Seg]) / SegLen : 0.f;

				const FTransform& A = Graph.CompSpace[Chain[Seg]];
				const FTransform& B = Graph.CompSpace[Chain[Seg + 1]];
				FTransform Sampled;
				Sampled.SetLocation(FMath::Lerp(A.GetLocation(), B.GetLocation(), Alpha));
				Sampled.SetRotation(FQuat::Slerp(A.GetRotation(), B.GetRotation(), Alpha));
				Sampled.SetScale3D(FMath::Lerp(A.GetScale3D(), B.GetScale3D(), Alpha));
				Out.Add(Sampled);
			}
			return Out;
		}

		TArray<FTransform> ResampleChainArcLength(const FSkeletonGraph& Graph,
			const TArray<int32>& Chain, int32 OutCount)
		{
			TArray<FTransform> Out;
			const int32 InputCount = Chain.Num();
			if (InputCount == 0 || OutCount <= 0)
			{
				return Out;
			}
			Out.Reserve(OutCount);

			if (OutCount == InputCount)
			{
				// Direct mapping - preserves exact input bone positions and rotations.
				for (int32 i = 0; i < InputCount; ++i)
				{
					Out.Add(Graph.CompSpace[Chain[i]]);
				}
				return Out;
			}

			// Arc-length resample. Cumulative distances along the input chain define a
			// parameterization; OutCount samples placed at equal arc fractions.
			TArray<float> ArcLen;
			ArcLen.SetNum(InputCount);
			ArcLen[0] = 0.f;
			for (int32 i = 1; i < InputCount; ++i)
			{
				ArcLen[i] = ArcLen[i - 1] + FVector::Dist(
					Graph.CompSpace[Chain[i]].GetLocation(),
					Graph.CompSpace[Chain[i - 1]].GetLocation());
			}
			const float TotalArc = ArcLen.Last();

			for (int32 k = 0; k < OutCount; ++k)
			{
				if (OutCount == 1 || TotalArc < UE_KINDA_SMALL_NUMBER || InputCount == 1)
				{
					Out.Add(Graph.CompSpace[Chain[0]]);
					continue;
				}
				const float TargetArc = (float(k) / float(OutCount - 1)) * TotalArc;
				int32 SegIdx = 0;
				while (SegIdx < InputCount - 2 && ArcLen[SegIdx + 1] < TargetArc)
				{
					++SegIdx;
				}
				const float SegLen = ArcLen[SegIdx + 1] - ArcLen[SegIdx];
				const float Alpha  = (SegLen > UE_KINDA_SMALL_NUMBER)
					? (TargetArc - ArcLen[SegIdx]) / SegLen : 0.f;
				FTransform WTM;
				WTM.SetLocation(FMath::Lerp(
					Graph.CompSpace[Chain[SegIdx]].GetLocation(),
					Graph.CompSpace[Chain[SegIdx + 1]].GetLocation(), Alpha));
				WTM.SetRotation(FQuat::Slerp(
					Graph.CompSpace[Chain[SegIdx]].GetRotation(),
					Graph.CompSpace[Chain[SegIdx + 1]].GetRotation(), Alpha));
				WTM.SetScale3D(FMath::Lerp(
					Graph.CompSpace[Chain[SegIdx]].GetScale3D(),
					Graph.CompSpace[Chain[SegIdx + 1]].GetScale3D(), Alpha));
				Out.Add(WTM);
			}
			return Out;
		}

		TArray<FTransform> SynthesizeEvenChain(const FTransform& From, const FTransform& To,
			int32 Count)
		{
			TArray<FTransform> Out;
			if (Count <= 0)
			{
				return Out;
			}
			Out.Reserve(Count);
			for (int32 k = 0; k < Count; ++k)
			{
				const float Alpha = float(k + 1) / float(Count + 1);
				FTransform SynthWTM;
				SynthWTM.SetLocation(FMath::Lerp(From.GetLocation(), To.GetLocation(), Alpha));
				SynthWTM.SetRotation(FQuat::Slerp(From.GetRotation(), To.GetRotation(), Alpha));
				SynthWTM.SetScale3D(FMath::Lerp(From.GetScale3D(), To.GetScale3D(), Alpha));
				Out.Add(SynthWTM);
			}
			return Out;
		}

		void SymmetrizeTransformPair(TArray<FTransform>& Left, TArray<FTransform>& Right)
		{
			const int32 Count = FMath::Min(Left.Num(), Right.Num());
			for (int32 i = 0; i < Count; ++i)
			{
				const FVector L = Left[i].GetLocation();
				const FVector R = Right[i].GetLocation();
				const float   Z    = (L.Z + R.Z) * 0.5f;
				const float   AbsY = (FMath::Abs(L.Y) + FMath::Abs(R.Y)) * 0.5f;
				Left[i].SetLocation(FVector(L.X, L.Y >= 0.f ? AbsY : -AbsY, Z));
				Right[i].SetLocation(FVector(R.X, R.Y >= 0.f ? AbsY : -AbsY, Z));
			}
		}

		int32 RemoveMostCollinearInterior(const FSkeletonGraph& Graph, TArray<int32>& Chain)
		{
			if (Chain.Num() < 3)
			{
				return INDEX_NONE;
			}

			float MinAngle = TNumericLimits<float>::Max();
			int32 MinPos   = INDEX_NONE;

			for (int32 Pos = 1; Pos < Chain.Num() - 1; ++Pos)
			{
				const FVector A = Graph.CompSpace[Chain[Pos - 1]].GetLocation();
				const FVector B = Graph.CompSpace[Chain[Pos    ]].GetLocation();
				const FVector C = Graph.CompSpace[Chain[Pos + 1]].GetLocation();

				const FVector Incoming = (B - A).GetSafeNormal();
				const FVector Outgoing = (C - B).GetSafeNormal();
				const float   Angle    = FMath::Acos(
					FMath::Clamp(FVector::DotProduct(Incoming, Outgoing), -1.f, 1.f));

				if (Angle < MinAngle)
				{
					MinAngle = Angle;
					MinPos = Pos;
				}
			}

			if (MinPos == INDEX_NONE)
			{
				return INDEX_NONE;
			}
			const int32 Removed = Chain[MinPos];
			Chain.RemoveAt(MinPos);
			return Removed;
		}

		void TrimChainToLength(const FSkeletonGraph& Graph, TArray<int32>& Chain, int32 MaxLen,
			TArray<int32>* OutRemoved)
		{
			while (Chain.Num() > MaxLen && Chain.Num() > 2)
			{
				const int32 Removed = RemoveMostCollinearInterior(Graph, Chain);
				if (Removed == INDEX_NONE)
				{
					break;
				}
				if (OutRemoved)
				{
					OutRemoved->Add(Removed);
				}
			}
		}

		int32 FEmitter::Emit(const FString& BoneName, const FTransform& WTM,
			const FTransform* ParentWTM, int32 ParentIdx)
		{
			FMeshBoneInfo Info;
			// A plan can hand us a name that an editable field or a preserved input bone already
			// took, and Modifier.Add asserts on a duplicate, so make the name unique first.
			Info.Name        = DataflowSkeletonNodes::MakeUniqueBoneName(EmittedNames, FName(*BoneName), &RenameCount);
			Info.ExportName  = Info.Name.ToString();
			Info.ParentIndex = ParentIdx;
			Modifier.Add(Info, ParentWTM ? WTM.GetRelativeTransform(*ParentWTM) : WTM);
			return NumAdded++;
		}

		void FEmitter::EmitSubtree(int32 BoneIdx, int32 ParentOutIdx, const FTransform& ParentWTM,
			bool bSpikeFilter, int32 SpikeMaxBoneCount)
		{
			for (const int32 Child : Graph.Children[BoneIdx])
			{
				if (ConsumedInputBones.Contains(Child))
				{
					continue;
				}
				if (bSpikeFilter && CountDirectedSubtree(Graph, Child) <= SpikeMaxBoneCount)
				{
					// Dropped deliberately, so it counts as accounted for.
					TArray<int32> Stack = { Child };
					while (!Stack.IsEmpty())
					{
						const int32 Bone = Stack.Pop();
						SubtreeHandledBones.Add(Bone);
						Stack.Append(Graph.Children[Bone]);
					}
					continue;
				}
				SubtreeHandledBones.Add(Child);
				const int32 NewIdx = Emit(Graph.NameOf(Child),
					Graph.CompSpace[Child], &ParentWTM, ParentOutIdx);
				EmitSubtree(Child, NewIdx, Graph.CompSpace[Child], bSpikeFilter, SpikeMaxBoneCount);
			}
		}

		void FEmitter::EmitChain(const TArray<int32>& Chain, const TArray<FString>& Names,
			const FString& Prefix, int32 ParentIdx, const FTransform& ParentWTM)
		{
			if (Names.IsEmpty() || Chain.IsEmpty())
			{
				return;
			}
			int32 CurIdx = ParentIdx;
			FTransform CurWTM = ParentWTM;
			for (int32 j = 0; j < Chain.Num(); ++j)
			{
				const FString BName = (j < Names.Num())
					? Prefix + Names[j]
					: FString::Printf(TEXT("%s%s_%02d"), *Prefix, *Names.Last(), j + 1);
				CurIdx = Emit(BName, Graph.CompSpace[Chain[j]], &CurWTM, CurIdx);
				CurWTM = Graph.CompSpace[Chain[j]];
			}
			EmitSubtree(Chain.Last(), CurIdx, CurWTM);
		}

		TPair<int32, FTransform> FEmitter::EmitChainT(const TArray<int32>& Chain,
			const TArray<FTransform>& XForms, const TArray<FString>& Names,
			const FString& Prefix, int32 ParentIdx, const FTransform& ParentWTM,
			bool bDoSubtree, int32 MaxEmit)
		{
			int32 CurIdx = ParentIdx;
			FTransform CurWTM = ParentWTM;
			if (Names.IsEmpty() || Chain.IsEmpty())
			{
				return { CurIdx, CurWTM };
			}
			const int32 EmitCount = FMath::Min(Chain.Num(), MaxEmit);
			for (int32 j = 0; j < EmitCount; ++j)
			{
				const FTransform& WTM = XForms.IsValidIndex(j) ? XForms[j] : Graph.CompSpace[Chain[j]];
				const FString BName = (j < Names.Num())
					? Prefix + Names[j]
					: FString::Printf(TEXT("%s%s_%02d"), *Prefix, *Names.Last(), j + 1);
				CurIdx = Emit(BName, WTM, &CurWTM, CurIdx);
				CurWTM = WTM;
			}
			if (bDoSubtree)
			{
				EmitSubtree(Chain.Last(), CurIdx, CurWTM);
			}
			return { CurIdx, CurWTM };
		}

		void FEmitter::MarkConsumed(int32 Bone)
		{
			ConsumedInputBones.Add(Bone);
		}

		void FEmitter::MarkConsumed(const TArray<int32>& Bones)
		{
			for (const int32 B : Bones)
			{
				ConsumedInputBones.Add(B);
			}
		}
	}
}
