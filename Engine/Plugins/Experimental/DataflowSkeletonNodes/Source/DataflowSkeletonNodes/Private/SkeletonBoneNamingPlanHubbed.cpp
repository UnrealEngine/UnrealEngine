// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletonBoneNamingPlanHubbed.h"

#include "SkeletonBoneNamingCore.h"
#include "Dataflow/DataflowSkeleton.h"

namespace DataflowSkeletonNodes
{
	namespace BoneNaming
	{
		bool RunHubbedPlan(const FHubbedPlanParams& Params, const FDataflowSkeleton& InSkeleton,
			FDataflowSkeleton& OutSkeleton, const FPlanDiagnostics& Diag)
		{
			// -- Steps 1-2: Component-space transforms, directed children, undirected
			//     adjacency, skeleton root.
			DataflowSkeletonNodes::BoneNaming::FSkeletonGraph Graph;
			if (!Graph.Build(InSkeleton))
			{
				return false;
			}

			const TArray<FMeshBoneInfo>& RefBoneInfo = *Graph.BoneInfo;
			const TArray<FTransform>&    CompSpace   = Graph.CompSpace;
			const TArray<FVector>&       Pos         = Graph.Pos;
			const int32                  NumBones    = Graph.NumBones;
			const TArray<TArray<int32>>& BoneChildren = Graph.Children;

			// -- Step 3: Find the two highest-effective-degree bones - pelvis and chest hubs.
			// Dragon pelvis: 2 hindlegs + tail + spine -> 4 substantial branches.
			// Dragon chest:  2 forelegs + 2 wings + neck + spine -> 6 substantial branches.
			// RAW degree fails for dragons whose feet have multiple toes (a 4-toe foot has
			// raw degree 5 - higher than the real pelvis's 4) or whose heads have multiple
			// horns. EFFECTIVE degree ignores neighbors whose own subtree is small
			// (<= Params.SpikeMaxBoneCount bones), so toes / horns / single-bone stubs don't inflate
			// a bone's count and steal a hub slot.
			int32 Hub1 = INDEX_NONE;
			int32 Hub2 = INDEX_NONE;
			int32 Deg1 = 0;
			int32 Deg2 = 0;
			DataflowSkeletonNodes::BoneNaming::FindTwoHubs(Graph, Params.SpikeMaxBoneCount, Hub1, Hub2, &Deg1, &Deg2);

			// Manual chest/pelvis overrides - bypass EffectiveDegree auto-detection when set.
			// After overrides apply, Hub1 holds the chest hub and Hub2 holds the pelvis hub, so
			// downstream code (BFS spine, branch classification) sees them in a consistent order
			// and the pelvis/chest classification step is forced to bHub1IsPelvis = false.
			const int32 ChestOverrideIdx  = DataflowSkeletonNodes::BoneNaming::FindBoneByName(Graph, Params.ChestBoneOverride);
			const int32 PelvisOverrideIdx = DataflowSkeletonNodes::BoneNaming::FindBoneByName(Graph, Params.PelvisBoneOverride);
			const bool  bUserHubOverride  = (ChestOverrideIdx != INDEX_NONE) || (PelvisOverrideIdx != INDEX_NONE);

			if (!Params.ChestBoneOverride.IsEmpty() && ChestOverrideIdx == INDEX_NONE)
			{
				Diag.Warnf(FString::Printf(TEXT("Params.ChestBoneOverride='%s' did not match any input bone - must be the EXACT input name (e.g. 'Bone_61', not '61')."),
					*Params.ChestBoneOverride));
			}
			if (!Params.PelvisBoneOverride.IsEmpty() && PelvisOverrideIdx == INDEX_NONE)
			{
				Diag.Warnf(FString::Printf(TEXT("Params.PelvisBoneOverride='%s' did not match any input bone - must be the EXACT input name."),
					*Params.PelvisBoneOverride));
			}

			if (ChestOverrideIdx != INDEX_NONE && PelvisOverrideIdx != INDEX_NONE)
			{
				Hub1 = ChestOverrideIdx;
				Hub2 = PelvisOverrideIdx;
			}
			else if (ChestOverrideIdx != INDEX_NONE)
			{
				// Force ChestOverride into Hub1. Keep Hub2 as the auto-detected non-chest one.
				// Nothing to do when Hub1 already is the override.
				if (Hub1 != ChestOverrideIdx)
				{
					if (Hub2 == ChestOverrideIdx)
					{
						Swap(Hub1, Hub2);
					}
					else
					{
						Hub2 = Hub1;
						Hub1 = ChestOverrideIdx;
					}
				}
			}
			else if (PelvisOverrideIdx != INDEX_NONE)
			{
				// Force PelvisOverride into Hub2. Nothing to do when Hub2 already is the override.
				if (Hub2 != PelvisOverrideIdx)
				{
					if (Hub1 == PelvisOverrideIdx)
					{
						Swap(Hub1, Hub2);
					}
					else
					{
						Hub1 = Hub2;
						Hub2 = PelvisOverrideIdx;
					}
				}
			}

			Diag.Infof(FString::Printf(TEXT("NumBones=%d  Hub1='%s' effDeg=%d  Hub2='%s' effDeg=%d%s"),
				NumBones,
				*RefBoneInfo[Hub1].Name.ToString(), Deg1,
				*RefBoneInfo[Hub2].Name.ToString(), Deg2,
				bUserHubOverride ? TEXT("  (manual override applied)") : TEXT("")));

			// -- Step 4: BFS shortest path between hubs = spine ----------------------------
			TArray<int32> SpineInput = DataflowSkeletonNodes::BoneNaming::BfsSpine(Graph, Hub1, Hub2);

			// -- Step 5: Unsigned spine axis -----------------------------------------------
			const FVector UpVec   = FVector(0.f, 0.f, 1.f);
			const FVector DownVec = FVector(0.f, 0.f, -1.f);
			const FVector RawAxis = (Pos[Hub2] - Pos[Hub1]).GetSafeNormal();

			// -- Step 6: Chains are walked with the two-stage WalkChain rule. Gap >= 2 by default;
			//     leg/wing branches get re-walked with gap >= 1 once classified (Step 11.25), so
			//     tip helpers get pruned but neck walks don't absorb head adornments.

			// -- Step 7: ComputeBranches at each hub, with spike filtering -----------------
			// Walked chains with <= Params.SpikeMaxBoneCount bones are dropped (dorsal spikes, horns,
			// ear stubs branching directly off the chest can't be mis-classified as a leg or
			// wing). This is the first line of defense against extraneous bones; the second
			// is the EmitSubtreeNoSpikes filter applied at the tail tip.
			const TSet<int32> SpineSet(SpineInput);
			TArray<FBoneChain> Branches1 = DataflowSkeletonNodes::BoneNaming::ComputeBranches(Graph, Hub1, SpineSet, RawAxis, DownVec);
			TArray<FBoneChain> Branches2 = DataflowSkeletonNodes::BoneNaming::ComputeBranches(Graph, Hub2, SpineSet, RawAxis, DownVec);

			// -- Step 8: Identify pelvis vs chest from skeleton anatomy --------------------
			// Priority order (hub degree comes first because medial-skeleton dragon inputs
			// rarely have head adornments, defeating the tip-degree signal):
			//   1. Hub degree count. A winged dragon's chest has 2 forelegs + 2 wings + neck +
			//      spine = 6 connections vs the pelvis's 2 hindlegs + tail + spine = 4. This
			//      is the strongest and most failure-resistant signal for the standard 4+2
			//      dragon. When degrees match (wingless, wyvern, or unusual topology), fall
			//      back to NonLegTipDegree, then to skeleton-root depth.
			//   2. NonLegTipDegree - head end has off-chain children at the neck tip.
			//   3. Skeleton-root depth (pelvis is shallower from a typical pelvis-rooted asset).
			//
			// Use the cached EFFECTIVE degree from Step 3 (Deg1/Deg2) here too - raw Adj.Num()
			// would mis-rank a foot with many toes or a head with many horns.
			const int32 HubDeg1  = Deg1;
			const int32 HubDeg2  = Deg2;
			const int32 Branchy1 = DataflowSkeletonNodes::BoneNaming::NonLegTipDegree(Graph, Branches1, Hub1, /*MinBranchCount=*/0);
			const int32 Branchy2 = DataflowSkeletonNodes::BoneNaming::NonLegTipDegree(Graph, Branches2, Hub2, /*MinBranchCount=*/0);

			bool bHub1IsPelvis = false;
			const TCHAR* ClassifySignal = TEXT("?");
			if (bUserHubOverride)
			{
				// Step 3 already placed chest in Hub1 and pelvis in Hub2 per the override.
				bHub1IsPelvis    = false;
				ClassifySignal   = TEXT("user-override");
			}
			else if (HubDeg1 != HubDeg2)
			{
				// Higher degree = chest (more limbs attached). Pelvis is the lower-degree hub.
				bHub1IsPelvis    = (HubDeg1 < HubDeg2);
				ClassifySignal   = TEXT("hub-degree");
			}
			else if (Branchy1 != Branchy2)
			{
				bHub1IsPelvis    = (Branchy1 < Branchy2);
				ClassifySignal   = TEXT("non-leg-tip-degree");
			}
			else
			{
				auto GetDepth = [&RefBoneInfo](int32 B) -> int32
				{
					int32 D = 0;
					for (int32 C = B; C != INDEX_NONE; C = RefBoneInfo[C].ParentIndex)
					{
						++D;
					}
					return D;
				};
				bHub1IsPelvis    = (GetDepth(Hub1) <= GetDepth(Hub2));
				ClassifySignal   = TEXT("root-depth");
			}
			if (Params.bFlipBodyAxis)
			{
				bHub1IsPelvis = !bHub1IsPelvis;
			}

			Diag.Infof(FString::Printf(TEXT("pelvis/chest by '%s' -> Pelvis='%s' Chest='%s'%s"),
				ClassifySignal,
				*RefBoneInfo[bHub1IsPelvis ? Hub1 : Hub2].Name.ToString(),
				*RefBoneInfo[bHub1IsPelvis ? Hub2 : Hub1].Name.ToString(),
				Params.bFlipBodyAxis ? TEXT("  (Params.bFlipBodyAxis applied)") : TEXT("")));

			const int32 PelvisHub = bHub1IsPelvis ? Hub1 : Hub2;
			const int32 ChestHub  = bHub1IsPelvis ? Hub2 : Hub1;

			TArray<FBoneChain> PBranches = bHub1IsPelvis ? MoveTemp(Branches1) : MoveTemp(Branches2);
			TArray<FBoneChain> CBranches = bHub1IsPelvis ? MoveTemp(Branches2) : MoveTemp(Branches1);

			// -- Step 9: Signed spine direction and lateral vector -------------------------
			const FVector SpineDir   = (Pos[ChestHub] - Pos[PelvisHub]).GetSafeNormal();
			const FVector LateralVec = FVector::CrossProduct(UpVec, SpineDir).GetSafeNormal();

			// -- Step 10: Ensure SpineInput runs pelvis -> chest ----------------------------
			if (SpineInput.Num() >= 2 && SpineInput[0] != PelvisHub)
			{
				for (int32 i = 0, j = SpineInput.Num() - 1; i < j; ++i, --j)
				{
					Swap(SpineInput[i], SpineInput[j]);
				}
			}

			// -- Step 11: Classify branches into limbs, neck and tail ------------------
			// Limbs are bilaterally symmetric: they appear as mirrored lateral pairs, while the neck
			// and tail sit on the midline. Counting the pairs therefore derives the limb count, and
			// splitting the chest pairs at their largest tip-height gap separates wings (high) from
			// forelegs (low) - both without an absolute angle or a manually entered count.
			//
			// The legacy branch reproduces the previous absolute-angle behavior for assets authored
			// against it. See FHubbedPlanParams::bUseLegacyAngleClassification.
			TArray<int32> DiscardedBranchBones;

			// Limb branches promoted from a split hub (see PromoteSplitHubBranches), keyed by first
			// bone. The value is the junction bone the branch hangs off, which is where its walk starts.
			TMap<int32, int32> PromotedFrom;

			TArray<FBoneChain> ChestLegs;
			TArray<FBoneChain> ChestWings;
			FBoneChain         NeckChain;
			bool               bHasNeck = false;
			TArray<FBoneChain> PelvisLegs;
			FBoneChain         TailChain;
			bool               bHasTail = false;

			// 0 means "derive it"; a positive value caps the derived pairs.
			const int32 MaxPairsPerHub = (Params.NumLegs  > 0) ? FMath::Max(1, Params.NumLegs / 2) : MAX_int32;
			const int32 MaxWingPairs   = (Params.NumWings > 0) ? FMath::Max(1, Params.NumWings / 2) : MAX_int32;

			if (Params.bUseLegacyAngleClassification)
			{
				const int32 NumForeLegs = Params.NumLegs / 2;
				const int32 NumHindLegs = Params.NumLegs / 2;

				Diag.Infof(FString::Printf(TEXT("legacy angle classification: %d chest branches (threshold=%.1f deg)"),
					CBranches.Num(), Params.WingAngleThreshold));

				TArray<FBoneChain> ChestNonLeg;
				for (FBoneChain& B : CBranches)
				{
					if (B.InitThetaDown < Params.WingAngleThreshold)
					{
						ChestLegs.Add(MoveTemp(B));
					}
					else
					{
						ChestNonLeg.Add(MoveTemp(B));
					}
				}
				CBranches.Reset();

				ChestLegs.Sort([](const FBoneChain& A, const FBoneChain& B)
				{
					return A.LateralExtent > B.LateralExtent;
				});
				for (int32 i = NumForeLegs; i < ChestLegs.Num(); ++i)
				{
					DiscardedBranchBones.Append(ChestLegs[i].Bones);
				}
				if (ChestLegs.Num() > NumForeLegs)
				{
					ChestLegs.SetNum(NumForeLegs);
				}

				if (ChestNonLeg.Num() > 0)
				{
					int32 NeckIdx          = INDEX_NONE;
					float BestForwardAlign = -FLT_MAX;
					for (int32 i = 0; i < ChestNonLeg.Num(); ++i)
					{
						if (ChestNonLeg[i].Bones.IsEmpty())
						{
							continue;
						}
						const FVector InitDir    = (Pos[ChestNonLeg[i].Bones[0]] - Pos[ChestHub]).GetSafeNormal();
						const float   ForwardDot = FVector::DotProduct(InitDir, SpineDir);
						if (ForwardDot > BestForwardAlign)
						{
							BestForwardAlign = ForwardDot;
							NeckIdx = i;
						}
					}
					if (NeckIdx != INDEX_NONE)
					{
						NeckChain = MoveTemp(ChestNonLeg[NeckIdx]);
						ChestNonLeg.RemoveAt(NeckIdx);
						bHasNeck = true;
					}
				}

				ChestWings = MoveTemp(ChestNonLeg);
				ChestWings.Sort([](const FBoneChain& A, const FBoneChain& B)
				{
					return A.LateralExtent > B.LateralExtent;
				});
				for (int32 i = Params.NumWings; i < ChestWings.Num(); ++i)
				{
					DiscardedBranchBones.Append(ChestWings[i].Bones);
				}
				if (ChestWings.Num() > Params.NumWings)
				{
					ChestWings.SetNum(Params.NumWings);
				}

				// Pelvis: top NumHindLegs by lateral extent are hindlegs, longest remaining is the tail.
				for (int32 i = 0; i < FMath::Min(PBranches.Num(), NumHindLegs); ++i)
				{
					PelvisLegs.Add(MoveTemp(PBranches[i]));
				}
				int32 BestIdx = INDEX_NONE;
				int32 BestLen = -1;
				for (int32 i = NumHindLegs; i < PBranches.Num(); ++i)
				{
					if (PBranches[i].Bones.Num() > BestLen)
					{
						BestLen = PBranches[i].Bones.Num();
						BestIdx = i;
					}
				}
				if (BestIdx != INDEX_NONE)
				{
					TailChain = MoveTemp(PBranches[BestIdx]);
					bHasTail  = true;
				}
				for (int32 i = NumHindLegs; i < PBranches.Num(); ++i)
				{
					if (i != BestIdx)
					{
						DiscardedBranchBones.Append(PBranches[i].Bones);
					}
				}
				PBranches.Reset();
			}
			else
			{
				float SkeletonMinZ  = 0.f;
				float SkeletonZSpan = 1.f;
				DataflowSkeletonNodes::BoneNaming::GetSkeletonZRange(Graph, SkeletonMinZ, SkeletonZSpan);
				const float BodyLength = static_cast<float>(FVector::Dist(Pos[PelvisHub], Pos[ChestHub]));

				// An unpaired off-midline branch means the body axis is probably mis-detected, or the
				// input really is asymmetric. Report it rather than promoting a lone branch to a limb.
				auto ReportUnpaired = [&Diag, &RefBoneInfo, &DiscardedBranchBones](
					TArray<FBoneChain>& Branches,
					const TArray<DataflowSkeletonNodes::BoneNaming::FBranchMetrics>& Unpaired,
					const TCHAR* HubLabel)
				{
					for (const DataflowSkeletonNodes::BoneNaming::FBranchMetrics& Metrics : Unpaired)
					{
						Diag.Warnf(FString::Printf(
							TEXT("%s branch '%s' has no mirrored partner (lateral=%.3f of body length) - not ")
							TEXT("treated as a limb. The body axis may be mis-detected, or the input is asymmetric."),
							HubLabel, *RefBoneInfo[Branches[Metrics.Branch].FirstBone].Name.ToString(),
							Metrics.SignedLateral));
						DiscardedBranchBones.Append(Branches[Metrics.Branch].Bones);
					}
				};

				using FMetrics     = DataflowSkeletonNodes::BoneNaming::FBranchMetrics;
				using FMetricsPair = TPair<FMetrics, FMetrics>;

				// The medial axis can split one 4-way hip or shoulder junction into two 3-way junctions
				// a bone apart, which roots one limb on the first tail, neck or spine bone instead of on
				// the hub. Its partner is then left unpaired at the hub. Look for the missing partner on
				// the junction bones adjacent to the hub, and keep it only if it lands on the opposite
				// side and every promoted branch ends up in a pair; otherwise the original
				// classification and its unpaired warning stand.
				auto PromoteSplitHubBranches = [&Graph, &Pos, &SpineInput, &SpineSet, &RawAxis, &DownVec, &LateralVec,
					&Params, &Diag, &RefBoneInfo, &PromotedFrom, BodyLength, SkeletonMinZ, SkeletonZSpan](
					int32 Hub, TArray<FBoneChain>& Branches,
					TArray<FMetrics>& Midline, TArray<FMetricsPair>& Pairs, TArray<FMetrics>& Unpaired,
					const TCHAR* HubLabel)
				{
					if (Unpaired.IsEmpty())
					{
						return;
					}

					// Junctions adjacent to the hub, each with the next bone along its own chain.
					TArray<TPair<int32, int32>> Junctions;
					for (const FMetrics& Metrics : Midline)
					{
						const FBoneChain& Branch = Branches[Metrics.Branch];
						if (Branch.Bones.Num() >= 2)
						{
							Junctions.Add({ Branch.Bones[0], Branch.Bones[1] });
						}
						else if (Branch.Bones.Num() == 1)
						{
							// The walk stopped at the junction because no subtree was clearly deepest,
							// so pick the continuation geometrically: the neighbor that carries on
							// straightest along hub -> junction.
							const int32   Junction  = Branch.Bones[0];
							const FVector Direction = (Pos[Junction] - Pos[Hub]).GetSafeNormal();
							int32 Continuation = INDEX_NONE;
							float BestAlign    = -FLT_MAX;
							for (const int32 Nb : Graph.Adj[Junction])
							{
								if (Nb == Hub)
								{
									continue;
								}
								const float Align = static_cast<float>(
									FVector::DotProduct((Pos[Nb] - Pos[Junction]).GetSafeNormal(), Direction));
								if (Align > BestAlign)
								{
									BestAlign    = Align;
									Continuation = Nb;
								}
							}
							if (Continuation != INDEX_NONE)
							{
								Junctions.Add({ Junction, Continuation });
							}
						}
					}
					if (SpineInput.Num() >= 3)
					{
						const int32 Last = SpineInput.Num() - 1;
						if (SpineInput[0] == Hub)
						{
							Junctions.Add({ SpineInput[1], SpineInput[2] });
						}
						else if (SpineInput[Last] == Hub)
						{
							Junctions.Add({ SpineInput[Last - 1], SpineInput[Last - 2] });
						}
					}

					// A +lateral unpaired branch needs a -lateral partner, and the reverse.
					int32 NeedLeft  = 0;
					int32 NeedRight = 0;
					for (const FMetrics& Metrics : Unpaired)
					{
						if (Metrics.SignedLateral > 0.f)
						{
							++NeedRight;
						}
						else
						{
							++NeedLeft;
						}
					}

					struct FCandidate
					{
						FBoneChain Chain;
						int32      Junction      = INDEX_NONE;
						float      SignedLateral = 0.f;
					};
					TArray<FCandidate> Candidates;
					const float SafeBodyLength = FMath::Max(BodyLength, UE_KINDA_SMALL_NUMBER);
					for (const TPair<int32, int32>& Junction : Junctions)
					{
						TArray<FBoneChain> SideBranches = DataflowSkeletonNodes::BoneNaming::ComputeSplitHubBranches(
							Graph, Hub, Junction.Key, Junction.Value, SpineSet, Params.SpikeMaxBoneCount, RawAxis, DownVec);
						for (FBoneChain& Side : SideBranches)
						{
							if (PromotedFrom.Contains(Side.FirstBone))
							{
								continue;	// Already promoted at the other hub.
							}
							const float Lateral = static_cast<float>(
								FVector::DotProduct(Pos[Side.FirstBone] - Pos[Hub], LateralVec)) / SafeBodyLength;
							if (FMath::Abs(Lateral) < Params.MidlineLateralFraction)
							{
								continue;
							}
							Candidates.Add({ MoveTemp(Side), Junction.Key, Lateral });
						}
					}
					Candidates.Sort([](const FCandidate& A, const FCandidate& B)
					{
						return FMath::Abs(A.SignedLateral) > FMath::Abs(B.SignedLateral);
					});

					TArray<FBoneChain> Extended = Branches;
					TArray<int32>      AddedBranches;
					TArray<int32>      AddedJunctions;
					for (const FCandidate& Candidate : Candidates)
					{
						int32& Need = (Candidate.SignedLateral > 0.f) ? NeedLeft : NeedRight;
						if (Need == 0)
						{
							continue;
						}
						--Need;
						AddedBranches.Add(Extended.Add(Candidate.Chain));
						AddedJunctions.Add(Candidate.Junction);
					}
					if (AddedBranches.IsEmpty())
					{
						return;
					}

					TArray<FMetrics>     NewMidline;
					TArray<FMetrics>     NewUnpaired;
					TArray<FMetricsPair> NewPairs;
					DataflowSkeletonNodes::BoneNaming::ClassifyHubBranches(Graph, Extended, Pos[Hub], LateralVec,
						BodyLength, SkeletonMinZ, SkeletonZSpan, Params.MidlineLateralFraction,
						NewMidline, NewPairs, NewUnpaired);
					for (const int32 Added : AddedBranches)
					{
						const bool bPaired = NewPairs.ContainsByPredicate([Added](const FMetricsPair& Pair)
						{
							return Pair.Key.Branch == Added || Pair.Value.Branch == Added;
						});
						if (!bPaired)
						{
							return;
						}
					}
					// Pairing is by rank within each side, so an added branch can reshuffle partners.
					// Every pair that existed before must survive unchanged.
					for (const FMetricsPair& Old : Pairs)
					{
						const bool bKept = NewPairs.ContainsByPredicate([&Old](const FMetricsPair& Pair)
						{
							return Pair.Key.Branch == Old.Key.Branch && Pair.Value.Branch == Old.Value.Branch;
						});
						if (!bKept)
						{
							return;
						}
					}

					for (int32 i = 0; i < AddedBranches.Num(); ++i)
					{
						const FBoneChain& Promoted = Extended[AddedBranches[i]];
						PromotedFrom.Add(Promoted.FirstBone, AddedJunctions[i]);
						Diag.Warnf(FString::Printf(
							TEXT("%s branch '%s' hangs off '%s', a junction next to the hub, not off the hub itself ")
							TEXT("(split hub) - promoted to pair an unpaired limb. Check the result if this is unexpected."),
							HubLabel, *RefBoneInfo[Promoted.FirstBone].Name.ToString(),
							*RefBoneInfo[AddedJunctions[i]].Name.ToString()));
					}
					Branches = MoveTemp(Extended);
					Midline  = MoveTemp(NewMidline);
					Pairs    = MoveTemp(NewPairs);
					Unpaired = MoveTemp(NewUnpaired);
				};

				// ---- Chest: limb pairs split into forelegs and wings; midline supplies the neck.
				TArray<DataflowSkeletonNodes::BoneNaming::FBranchMetrics> ChestMidline;
				TArray<DataflowSkeletonNodes::BoneNaming::FBranchMetrics> ChestUnpaired;
				TArray<TPair<DataflowSkeletonNodes::BoneNaming::FBranchMetrics,
							 DataflowSkeletonNodes::BoneNaming::FBranchMetrics>> ChestPairs;
				DataflowSkeletonNodes::BoneNaming::ClassifyHubBranches(Graph, CBranches, Pos[ChestHub], LateralVec,
					BodyLength, SkeletonMinZ, SkeletonZSpan, Params.MidlineLateralFraction,
					ChestMidline, ChestPairs, ChestUnpaired);
				PromoteSplitHubBranches(ChestHub, CBranches, ChestMidline, ChestPairs, ChestUnpaired, TEXT("chest"));

				ChestPairs.Sort([](const TPair<DataflowSkeletonNodes::BoneNaming::FBranchMetrics,
							 DataflowSkeletonNodes::BoneNaming::FBranchMetrics>& A, const TPair<DataflowSkeletonNodes::BoneNaming::FBranchMetrics,
							 DataflowSkeletonNodes::BoneNaming::FBranchMetrics>& B)
				{
					return DataflowSkeletonNodes::BoneNaming::PairTipHeight(A) < DataflowSkeletonNodes::BoneNaming::PairTipHeight(B);
				});

				int32 WingStart = DataflowSkeletonNodes::BoneNaming::FindTipHeightSplit(ChestPairs, Params.MinWingHeightGap);
				if (WingStart == INDEX_NONE)
				{
					WingStart = ChestPairs.Num();	// No qualifying gap: every chest pair is a foreleg.
				}

				for (int32 i = 0; i < ChestPairs.Num(); ++i)
				{
					const bool  bIsWing   = (i >= WingStart);
					const int32 SlotInSet = bIsWing ? (i - WingStart) : i;
					const int32 Cap       = bIsWing ? MaxWingPairs : MaxPairsPerHub;
					TArray<FBoneChain>& Dest = bIsWing ? ChestWings : ChestLegs;

					if (SlotInSet >= Cap)
					{
						DiscardedBranchBones.Append(CBranches[ChestPairs[i].Key.Branch].Bones);
						DiscardedBranchBones.Append(CBranches[ChestPairs[i].Value.Branch].Bones);
						continue;
					}
					// Key is the +lateral side, so left is added first, which is the order downstream expects.
					Dest.Add(MoveTemp(CBranches[ChestPairs[i].Key.Branch]));
					Dest.Add(MoveTemp(CBranches[ChestPairs[i].Value.Branch]));
				}

				// Neck: the midline branch reaching furthest forward along the spine.
				{
					int32 NeckMidline      = INDEX_NONE;
					float BestForwardAlign = -FLT_MAX;
					for (int32 i = 0; i < ChestMidline.Num(); ++i)
					{
						const FBoneChain& Branch = CBranches[ChestMidline[i].Branch];
						if (Branch.Bones.IsEmpty())
						{
							continue;
						}
						const FVector InitDir    = (Pos[Branch.Bones[0]] - Pos[ChestHub]).GetSafeNormal();
						const float   ForwardDot = static_cast<float>(FVector::DotProduct(InitDir, SpineDir));
						if (ForwardDot > BestForwardAlign)
						{
							BestForwardAlign = ForwardDot;
							NeckMidline = i;
						}
					}
					for (int32 i = 0; i < ChestMidline.Num(); ++i)
					{
						if (i == NeckMidline)
						{
							NeckChain = MoveTemp(CBranches[ChestMidline[i].Branch]);
							bHasNeck  = true;
						}
						else
						{
							DiscardedBranchBones.Append(CBranches[ChestMidline[i].Branch].Bones);
						}
					}
				}
				ReportUnpaired(CBranches, ChestUnpaired, TEXT("chest"));
				CBranches.Reset();

				// ---- Pelvis: limb pairs are the hindlegs; longest midline branch is the tail.
				TArray<DataflowSkeletonNodes::BoneNaming::FBranchMetrics> PelvisMidline;
				TArray<DataflowSkeletonNodes::BoneNaming::FBranchMetrics> PelvisUnpaired;
				TArray<TPair<DataflowSkeletonNodes::BoneNaming::FBranchMetrics,
							 DataflowSkeletonNodes::BoneNaming::FBranchMetrics>> PelvisPairs;
				DataflowSkeletonNodes::BoneNaming::ClassifyHubBranches(Graph, PBranches, Pos[PelvisHub], LateralVec,
					BodyLength, SkeletonMinZ, SkeletonZSpan, Params.MidlineLateralFraction,
					PelvisMidline, PelvisPairs, PelvisUnpaired);
				PromoteSplitHubBranches(PelvisHub, PBranches, PelvisMidline, PelvisPairs, PelvisUnpaired, TEXT("pelvis"));

				for (int32 i = 0; i < PelvisPairs.Num(); ++i)
				{
					if (i >= MaxPairsPerHub)
					{
						DiscardedBranchBones.Append(PBranches[PelvisPairs[i].Key.Branch].Bones);
						DiscardedBranchBones.Append(PBranches[PelvisPairs[i].Value.Branch].Bones);
						continue;
					}
					PelvisLegs.Add(MoveTemp(PBranches[PelvisPairs[i].Key.Branch]));
					PelvisLegs.Add(MoveTemp(PBranches[PelvisPairs[i].Value.Branch]));
				}

				{
					int32 TailMidline = INDEX_NONE;
					int32 BestLen     = -1;
					for (int32 i = 0; i < PelvisMidline.Num(); ++i)
					{
						if (PelvisMidline[i].ChainLength > BestLen)
						{
							BestLen = PelvisMidline[i].ChainLength;
							TailMidline = i;
						}
					}
					for (int32 i = 0; i < PelvisMidline.Num(); ++i)
					{
						if (i == TailMidline)
						{
							TailChain = MoveTemp(PBranches[PelvisMidline[i].Branch]);
							bHasTail  = true;
						}
						else
						{
							DiscardedBranchBones.Append(PBranches[PelvisMidline[i].Branch].Bones);
						}
					}
				}
				ReportUnpaired(PBranches, PelvisUnpaired, TEXT("pelvis"));
				PBranches.Reset();

				Diag.Infof(FString::Printf(
					TEXT("symmetry classification: chest pairs=%d (wings from pair %d), chest midline=%d, ")
					TEXT("unpaired=%d; pelvis pairs=%d, midline=%d, unpaired=%d; bodyLength=%.1f"),
					ChestPairs.Num(), WingStart, ChestMidline.Num(), ChestUnpaired.Num(),
					PelvisPairs.Num(), PelvisMidline.Num(), PelvisUnpaired.Num(), BodyLength));
			}

			// PelvisLegs / ChestLegs are now populated by whichever classification ran, so report
			// them directly rather than re-deriving counts that only the legacy branch knows.
			Diag.Infof(FString::Printf(TEXT("classified  ChestLegs=%d  ChestWings=%d  Neck=%s  PelvisLegs=%d  Tail=%s"),
				ChestLegs.Num(), ChestWings.Num(),
				bHasNeck ? *RefBoneInfo[NeckChain.FirstBone].Name.ToString() : TEXT("(none)"),
				PelvisLegs.Num(),
				bHasTail ? *RefBoneInfo[TailChain.FirstBone].Name.ToString() : TEXT("(none)")));

			for (int32 i = 0; i < ChestLegs.Num(); ++i)
			{
				Diag.Infof(FString::Printf(TEXT("  ChestLeg[%d]  first='%s' last='%s' chainLen=%d"),
					   i,
					   *RefBoneInfo[ChestLegs[i].FirstBone].Name.ToString(),
					   ChestLegs[i].Bones.Num() > 0 ? *RefBoneInfo[ChestLegs[i].Bones.Last()].Name.ToString() : TEXT("(empty)"),
					   ChestLegs[i].Bones.Num()));
			}
			for (int32 i = 0; i < ChestWings.Num(); ++i)
			{
				Diag.Infof(FString::Printf(TEXT("  ChestWing[%d] first='%s' last='%s' chainLen=%d"),
					   i,
					   *RefBoneInfo[ChestWings[i].FirstBone].Name.ToString(),
					   ChestWings[i].Bones.Num() > 0 ? *RefBoneInfo[ChestWings[i].Bones.Last()].Name.ToString() : TEXT("(empty)"),
					   ChestWings[i].Bones.Num()));
			}
			if (bHasNeck)
			{
				Diag.Infof(FString::Printf(TEXT("  Neck       first='%s' chainLen=%d  headBone='%s'"),
					   *RefBoneInfo[NeckChain.FirstBone].Name.ToString(), NeckChain.Bones.Num(),
					   *RefBoneInfo[NeckChain.Bones.Last()].Name.ToString()));
			}


			for (int32 i = 0; i < PelvisLegs.Num(); ++i)
			{
				Diag.Infof(FString::Printf(TEXT("  PelvisLeg[%d] first='%s' last='%s' chainLen=%d"),
					   i,
					   *RefBoneInfo[PelvisLegs[i].FirstBone].Name.ToString(),
					   PelvisLegs[i].Bones.Num() > 0 ? *RefBoneInfo[PelvisLegs[i].Bones.Last()].Name.ToString() : TEXT("(empty)"),
					   PelvisLegs[i].Bones.Num()));
			}
			if (bHasTail)
			{
				Diag.Infof(FString::Printf(TEXT("  Tail       first='%s' chainLen=%d"),
					   *RefBoneInfo[TailChain.FirstBone].Name.ToString(), TailChain.Bones.Num()));
			}

			// -- L/R sort: left side has higher LateralVec dot.
			DataflowSkeletonNodes::BoneNaming::SortLR(Graph, PelvisLegs, Pos[PelvisHub], LateralVec);
			DataflowSkeletonNodes::BoneNaming::SortLR(Graph, ChestLegs,  Pos[ChestHub],  LateralVec);
			DataflowSkeletonNodes::BoneNaming::SortLR(Graph, ChestWings, Pos[ChestHub],  LateralVec);

			// -- Step 11.25: Re-walk classified limbs with gap=1 --------------------------
			// Aggressive rule prunes tip helpers (wrist twist joints, IK targets) that the
			// conservative gap=2 default wouldn't extend past.
			// A promoted split-hub branch is not adjacent to the hub, so it walks away from its junction.
			auto Rewalk = [&Graph, &PromotedFrom](FBoneChain& Chain, int32 Hub)
			{
				if (Chain.FirstBone == INDEX_NONE)
				{
					return;
				}
				const int32* Junction = PromotedFrom.Find(Chain.FirstBone);
				Chain.Bones = DataflowSkeletonNodes::BoneNaming::WalkChain(Graph, Chain.FirstBone,
					Junction ? *Junction : Hub,
					/*OutLinearLen=*/nullptr, /*RequiredGap=*/1, /*bAnatomicalBranchStop=*/true);
			};
			for (FBoneChain& B : PelvisLegs)
			{
				Rewalk(B, PelvisHub);
			}
			for (FBoneChain& B : ChestLegs)
			{
				Rewalk(B, ChestHub);
			}
			for (FBoneChain& B : ChestWings)
			{
				Rewalk(B, ChestHub);
			}

			// -- Cap leg chain length to Params.NumLegJoints so forelegs and hindlegs end up with the
			// same number of named bones. Bones beyond the cap stay in the input (they're not
			// added to ConsumedInputBones below) and come through via EmitSubtree at the leg
			// tip with their input names. Wings are not capped - their chain length is
			// controlled separately by Params.WingJointNames / Params.WingFingerCount.
			if (Params.bCapLegChains)
			{
				const int32 LegCap = FMath::Max(1, Params.NumLegJoints);
				auto CapChain = [LegCap](FBoneChain& B)
				{
					if (B.Bones.Num() > LegCap)
					{
						B.Bones.SetNum(LegCap);
					}
				};
				for (FBoneChain& B : PelvisLegs)
				{
					CapChain(B);
				}
				for (FBoneChain& B : ChestLegs)
				{
					CapChain(B);
				}
			}

			// -- Promoted split-hub pairs: the two sides of the split can differ by a bone, which
			//     would name one side further down the limb (r_ball mirroring l_foot). Drop interior
			//     bones from the longer side, the one that bends the chain least first, keeping the
			//     limb root and the tip where the toes branch. Dropped bones count as discarded.
			//     The longer side is trimmed whichever side was promoted, so a hub-side limb can lose
			//     a bone when the promoted side is the shorter one; the Info line names it.
			if (!PromotedFrom.IsEmpty())
			{
				auto MatchPromotedPairs = [&Pos, &PromotedFrom, &DiscardedBranchBones, &Diag, &RefBoneInfo](TArray<FBoneChain>& Chains)
				{
					// Chains hold left/right pairs at consecutive indices.
					for (int32 i = 0; i + 1 < Chains.Num(); i += 2)
					{
						if (!PromotedFrom.Contains(Chains[i].FirstBone) && !PromotedFrom.Contains(Chains[i + 1].FirstBone))
						{
							continue;
						}
						const int32 Target  = FMath::Min(Chains[i].Bones.Num(), Chains[i + 1].Bones.Num());
						TArray<int32>& Longer = (Chains[i].Bones.Num() > Target) ? Chains[i].Bones : Chains[i + 1].Bones;
						while (Longer.Num() > Target && Longer.Num() > 2)
						{
							int32 BestIndex = INDEX_NONE;
							float BestBend  = TNumericLimits<float>::Max();
							for (int32 k = 1; k + 1 < Longer.Num(); ++k)
							{
								const float Bend = FMath::PointDistToSegment(Pos[Longer[k]], Pos[Longer[k - 1]], Pos[Longer[k + 1]]);
								if (Bend < BestBend)
								{
									BestBend  = Bend;
									BestIndex = k;
								}
							}
							Diag.Infof(FString::Printf(TEXT("split hub: dropped interior bone '%s' so the promoted limb pair has matching joints"),
								*RefBoneInfo[Longer[BestIndex]].Name.ToString()));
							DiscardedBranchBones.Add(Longer[BestIndex]);
							Longer.RemoveAt(BestIndex);
						}
					}
				};
				MatchPromotedPairs(PelvisLegs);
				MatchPromotedPairs(ChestLegs);
				MatchPromotedPairs(ChestWings);
			}

			// -- Step 11.5: Truncate the neck chain at the actual head.
			if (bHasNeck)
			{
				DataflowSkeletonNodes::BoneNaming::TruncateAtHead(Graph, NeckChain, ChestHub, Params.HeadBoneOverride);
			}

			// -- Step 12: Mark all input bones emitted as renamed chain bones --------------
			TArray<int32> ConsumedBones;
			ConsumedBones.Append(SpineInput);
			ConsumedBones.Append(DiscardedBranchBones);
			for (const FBoneChain& C : PelvisLegs)
			{
				ConsumedBones.Append(C.Bones);
			}
			for (const FBoneChain& C : ChestLegs)
			{
				ConsumedBones.Append(C.Bones);
			}
			for (const FBoneChain& C : ChestWings)
			{
				ConsumedBones.Append(C.Bones);
			}
			if (bHasNeck)
			{
				ConsumedBones.Append(NeckChain.Bones);
			}
			if (bHasTail)
			{
				ConsumedBones.Append(TailChain.Bones);
			}

			// -- Step 13: Emit FDataflowSkeleton -------------------------------------------
			// FReferenceSkeletonModifier's destructor calls RebuildRefSkeleton - the skeleton
			// is unusable downstream until that fires. Scope the modifier so it commits before
			// this function returns; the calling node then moves OutSkeleton into SetValue, and
			// an un-rebuilt skeleton would reach downstream nodes (e.g. SymmetrizeSkeleton) empty.
			{
				FReferenceSkeletonModifier Mod = OutSkeleton.ModifySkeleton();

				DataflowSkeletonNodes::BoneNaming::FEmitter Emitter(Graph, Mod);
				Emitter.MarkConsumed(ConsumedBones);

				// Short local names for the FEmitter calls used throughout the steps below.
				auto Emit = [&Emitter](const FString& BoneName, const FTransform& WTM,
								const FTransform* ParentWTM, int32 ParentIdx) -> int32
				{
					return Emitter.Emit(BoneName, WTM, ParentWTM, ParentIdx);
				};
				auto EmitSubtree = [&Emitter](int32 BoneIdx, int32 ParentOutIdx, const FTransform& ParentWTM)
				{
					Emitter.EmitSubtree(BoneIdx, ParentOutIdx, ParentWTM);
				};
				auto EmitSubtreeNoSpikes = [&Emitter, &Params](int32 BoneIdx, int32 ParentOutIdx, const FTransform& ParentWTM)
				{
					Emitter.EmitSubtree(BoneIdx, ParentOutIdx, ParentWTM,
						/*bSpikeFilter=*/true, Params.SpikeMaxBoneCount);
				};
				auto EmitChainTRet = [&Emitter](const TArray<int32>& Chain, const TArray<FTransform>& XForms,
										 const TArray<FString>& Names, const FString& Prefix,
										 int32 ParentIdx, const FTransform& ParentWTM,
										 bool bDoSubtree, int32 MaxEmit = INT32_MAX) -> TPair<int32, FTransform>
				{
					return Emitter.EmitChainT(Chain, XForms, Names, Prefix, ParentIdx, ParentWTM,
						bDoSubtree, MaxEmit);
				};

				// EmitWingChain: Params.WingJointNames for the main chain; extras become wing_finger_NN.
				// (FEmitter::EmitChain's last-name-plus-index fallback would produce "wing_wrist_01" - ugly.)
				auto EmitWingChain = [&Params, &Emit, &CompSpace, &EmitSubtree](
					const TArray<int32>& Chain, const FString& Prefix, int32 ParentIdx, const FTransform& ParentWTM)
				{
					if (Chain.IsEmpty())
					{
						return;
					}
					int32 CurIdx = ParentIdx;
					FTransform CurWTM = ParentWTM;
					const int32 NamedCount = Params.WingJointNames.Num();
					for (int32 j = 0; j < Chain.Num(); ++j)
					{
						FString BName;
						if (j < NamedCount)
						{
							BName = Prefix + Params.WingJointNames[j];
						}
						else
						{
							BName = FString::Printf(TEXT("%swing_finger_%02d"), *Prefix, j - NamedCount + 1);
						}
						CurIdx = Emit(BName, CompSpace[Chain[j]], &CurWTM, CurIdx);
						CurWTM = CompSpace[Chain[j]];
					}
					EmitSubtree(Chain.Last(), CurIdx, CurWTM);
				};

				// -- 1. Pelvis (output root) ---------------------------------------------------
				const FTransform PelvisWTM = CompSpace[PelvisHub];
				const int32      PelvisIdx = Emit(TEXT("pelvis"), PelvisWTM, nullptr, INDEX_NONE);

				// -- 2. Chest WTM. Start from the input chest position and apply Params.ChestRaiseZ and
				//     Params.ChestForwardOffset on top (both default 0), so the input chest height
				//     is preserved.
				FTransform ChestWTM = (SpineInput.Num() >= 2) ? CompSpace[ChestHub] : PelvisWTM;
				{
					FVector P = ChestWTM.GetLocation();
					P.Z += Params.ChestRaiseZ;
					P   += SpineDir * Params.ChestForwardOffset;
					ChestWTM.SetLocation(P);
				}

				// -- 3. Spine bones + chest. Params.SpineJointCount == 0 (default): preserve input spine
				//     bones at their CompSpace positions - each intermediate bone on the BFS path
				//     from pelvis to chest gets emitted as spine_NN. Spike children of intermediate
				//     spine bones never reach the output because EmitSubtree only runs at chain
				//     tips, not at every spine bone. > 0: synthesize N evenly-spaced spine bones
				//     between pelvis and chest (old behavior; loses input curvature).
				int32      LastSpineIdx = PelvisIdx;
				FTransform LastSpineWTM = PelvisWTM;
				if (Params.SpineJointCount > 0)
				{
					const TArray<FTransform> SpineWTMs =
						DataflowSkeletonNodes::BoneNaming::SynthesizeEvenChain(PelvisWTM, ChestWTM, Params.SpineJointCount);
					for (int32 k = 0; k < SpineWTMs.Num(); ++k)
					{
						LastSpineIdx = Emit(FString::Printf(TEXT("spine_%02d"), k + 1), SpineWTMs[k], &LastSpineWTM, LastSpineIdx);
						LastSpineWTM = SpineWTMs[k];
					}
				}
				else if (SpineInput.Num() >= 3)
				{
					// SpineInput is [pelvis, ..., chest]; emit only the interior bones (the endpoints
					// are emitted as 'pelvis' and 'chest').
					for (int32 k = 1; k < SpineInput.Num() - 1; ++k)
					{
						const FTransform WTM = CompSpace[SpineInput[k]];
						LastSpineIdx = Emit(FString::Printf(TEXT("spine_%02d"), k), WTM, &LastSpineWTM, LastSpineIdx);
						LastSpineWTM = WTM;
					}
				}
				LastSpineIdx = Emit(TEXT("chest"), ChestWTM, &LastSpineWTM, LastSpineIdx);
				LastSpineWTM = ChestWTM;

				// -- 4. Forelegs (off chest). Each foreleg input chain is emitted at its CompSpace
				//     positions, renamed by Params.ForeLegJointNames. When Params.bRaiseClavicles is
				//     true the clavicle is raised to chest Z and the upperarm lerped toward it by
				//     Params.ClavicleRaiseFraction. Transforms are built for every foreleg FIRST so
				//     that Params.bSymmetrizeLegPairs can mirror the left/right pair before emission.
				auto BuildForeLegTransforms = [&ChestWTM, &CompSpace, &Params](const TArray<int32>& Chain) -> TArray<FTransform>
				{
					TArray<FTransform> XForms;
					XForms.Reserve(Chain.Num());
					if (Chain.IsEmpty())
					{
						return XForms;
					}
					const float ChestZ    = ChestWTM.GetLocation().Z;
					const float OrigClavZ = CompSpace[Chain[0]].GetLocation().Z;
					for (int32 j = 0; j < Chain.Num(); ++j)
					{
						FTransform WTM = CompSpace[Chain[j]];
						if (Params.bRaiseClavicles)
						{
							FVector P = WTM.GetLocation();
							if (j == 0) // clavicle
							{
								P.Z = ChestZ;
							}
							else if (j == 1) // upperarm
							{
								P.Z = FMath::Lerp(OrigClavZ, ChestZ, Params.ClavicleRaiseFraction);
							}
							WTM.SetLocation(P);
						}
						XForms.Add(WTM);
					}
					return XForms;
				};

				TArray<TArray<FTransform>> ForeLegXForms;
				ForeLegXForms.Reserve(ChestLegs.Num());
				for (const FBoneChain& C : ChestLegs)
				{
					ForeLegXForms.Add(BuildForeLegTransforms(C.Bones));
				}
				if (Params.bSymmetrizeLegPairs && ForeLegXForms.Num() >= 2)
				{
					DataflowSkeletonNodes::BoneNaming::SymmetrizeTransformPair(ForeLegXForms[0], ForeLegXForms[1]);
				}

				for (int32 k = 0; k < ChestLegs.Num(); ++k)
				{
					if (ChestLegs[k].Bones.IsEmpty() || Params.ForeLegJointNames.IsEmpty())
					{
						continue;
					}
					const FString Prefix = (k == 0) ? TEXT("l_") : (k == 1) ? TEXT("r_")
										  : FString::Printf(TEXT("foreleg_%02d_"), k + 1);
					EmitChainTRet(ChestLegs[k].Bones, ForeLegXForms[k], Params.ForeLegJointNames, Prefix,
						LastSpineIdx, LastSpineWTM, /*bDoSubtree=*/true);
				}

				// -- 5. Wings (off chest). Emitted at input positions - no special biped-style
				//     position remap. L/R prefixed based on the L/R sort above.
				for (int32 w = 0; w < ChestWings.Num(); ++w)
				{
					const FString Prefix = (w == 0) ? TEXT("l_") : (w == 1) ? TEXT("r_")
										  : FString::Printf(TEXT("wing_%02d_"), w + 1);
					EmitWingChain(ChestWings[w].Bones, Prefix, LastSpineIdx, LastSpineWTM);
				}

				// -- 6. Neck and head. Params.NeckJointCount == 0 (default): preserve input neck bones -
				//     each intermediate bone in NeckChain becomes neck_NN at its CompSpace position,
				//     and the last bone becomes 'head'. > 0: synthesize N evenly-spaced neck bones.
				//     The head bone always emits with EmitSubtree so eyes / jaw / ears / horns
				//     come through unchanged.
				if (bHasNeck && !NeckChain.Bones.IsEmpty())
				{
					const FTransform HeadWTM = CompSpace[NeckChain.Bones.Last()];
					int32      CurIdx = LastSpineIdx;
					FTransform CurWTM = LastSpineWTM;

					if (Params.NeckJointCount > 0)
					{
						const TArray<FTransform> NeckWTMs =
							DataflowSkeletonNodes::BoneNaming::SynthesizeEvenChain(LastSpineWTM, HeadWTM, Params.NeckJointCount);
						for (int32 k = 0; k < NeckWTMs.Num(); ++k)
						{
							CurIdx = Emit(FString::Printf(TEXT("neck_%02d"), k + 1), NeckWTMs[k], &CurWTM, CurIdx);
							CurWTM = NeckWTMs[k];
						}
					}
					else
					{
						for (int32 k = 0; k < NeckChain.Bones.Num() - 1; ++k)
						{
							const FTransform WTM = CompSpace[NeckChain.Bones[k]];
							CurIdx = Emit(FString::Printf(TEXT("neck_%02d"), k + 1), WTM, &CurWTM, CurIdx);
							CurWTM = WTM;
						}
					}

					CurIdx = Emit(TEXT("head"), HeadWTM, &CurWTM, CurIdx);

					// Diagnostic: show what's hanging off the head bone in the input, and whether
					// each child got emitted or skipped. If a jaw / eyes / horns aren't appearing in
					// the output, this tells us whether they're (a) not children of the head at all,
					// (b) children but in ConsumedInputBones (the neck WalkChain ate them), or
					// (c) actually getting emitted under their input name.
					const int32 HeadBoneIdx = NeckChain.Bones.Last();
					Diag.Infof(FString::Printf(TEXT("head bone '%s' has %d directed children:"),
						*RefBoneInfo[HeadBoneIdx].Name.ToString(), BoneChildren[HeadBoneIdx].Num()));
					for (const int32 Child : BoneChildren[HeadBoneIdx])
					{
						const bool bConsumed = Emitter.IsConsumed(Child);
						Diag.Infof(FString::Printf(TEXT("    child '%s' -> %s"),
							*RefBoneInfo[Child].Name.ToString(),
							bConsumed ? TEXT("CONSUMED (in chain) - skipped") : TEXT("will be emitted via EmitSubtree")));
					}

					EmitSubtree(NeckChain.Bones.Last(), CurIdx, HeadWTM);
				}

				// -- 7. Hindlegs. Each input chain is emitted at its CompSpace positions, renamed
				//     per Params.HindLegJointNames. Off-chain children of the leg tip (toes, claws, dewclaws)
				//     come through via EmitSubtree. Only when the leg tip has no such children and
				//     Params.ToeCountPerFoot > 0 are N synthesized toes fanned forward from the tip instead.
				auto EmitToes = [&Params, &PelvisWTM, &SpineDir, &LateralVec, &Emit](int32 ParentOutIdx, const FTransform& ParentWTM, const FString& Prefix)
				{
					if (Params.ToeCountPerFoot <= 0)
					{
						return;
					}
					const FVector ParentPos = ParentWTM.GetLocation();
					const float   LegSpan   = FMath::Max(UE_KINDA_SMALL_NUMBER,
														  FVector::Dist(PelvisWTM.GetLocation(), ParentPos));
					const float   ToeLen    = LegSpan * 0.20f;
					const float   FanWidth  = LegSpan * 0.18f;
					for (int32 k = 0; k < Params.ToeCountPerFoot; ++k)
					{
						const float LateralFraction = (Params.ToeCountPerFoot == 1) ? 0.f
											   : ((static_cast<float>(k) - (Params.ToeCountPerFoot - 1) * 0.5f) / static_cast<float>(Params.ToeCountPerFoot - 1));
						const FVector ToePos  = ParentPos + SpineDir * ToeLen + LateralVec * LateralFraction * FanWidth;
						FTransform    ToeWTM  = ParentWTM;
						ToeWTM.SetLocation(ToePos);
						Emit(FString::Printf(TEXT("%stoe_%02d"), *Prefix, k + 1), ToeWTM, &ParentWTM, ParentOutIdx);
					}
				};

				auto BuildHindLegTransforms = [&PelvisWTM, &CompSpace, &Params](const TArray<int32>& Chain) -> TArray<FTransform>
				{
					TArray<FTransform> XForms;
					XForms.Reserve(Chain.Num());
					const float PelvisZ = PelvisWTM.GetLocation().Z;
					for (int32 j = 0; j < Chain.Num(); ++j)
					{
						FTransform WTM = CompSpace[Chain[j]];
						if (Params.bRaiseThighs && j == 0)
						{
							FVector P = WTM.GetLocation();
							P.Z = PelvisZ;
							WTM.SetLocation(P);
						}
						XForms.Add(WTM);
					}
					return XForms;
				};

				TArray<TArray<FTransform>> HindLegXForms;
				HindLegXForms.Reserve(PelvisLegs.Num());
				for (const FBoneChain& C : PelvisLegs)
				{
					HindLegXForms.Add(BuildHindLegTransforms(C.Bones));
				}
				if (Params.bSymmetrizeLegPairs && HindLegXForms.Num() >= 2)
				{
					DataflowSkeletonNodes::BoneNaming::SymmetrizeTransformPair(HindLegXForms[0], HindLegXForms[1]);
				}

				for (int32 k = 0; k < PelvisLegs.Num(); ++k)
				{
					const TArray<int32>& Chain = PelvisLegs[k].Bones;
					if (Chain.IsEmpty() || Params.HindLegJointNames.IsEmpty())
					{
						continue;
					}
					const FString Prefix = (k == 0) ? TEXT("l_") : (k == 1) ? TEXT("r_")
										  : FString::Printf(TEXT("hindleg_%02d_"), k + 1);

					const TPair<int32, FTransform> Tip = EmitChainTRet(Chain, HindLegXForms[k],
						Params.HindLegJointNames, Prefix, PelvisIdx, PelvisWTM, /*bDoSubtree=*/false);

					// Does the leg tip have any input children we should preserve as natural toes/claws?
					bool bHasInputChildren = false;
					for (const int32 Child : BoneChildren[Chain.Last()])
					{
						if (!Emitter.IsConsumed(Child))
						{
							bHasInputChildren = true;
							break;
						}
					}

					if (bHasInputChildren)
					{
						// Preserve input toes/claws as-is with their original names.
						EmitSubtree(Chain.Last(), Tip.Key, Tip.Value);
					}
					else if (Params.ToeCountPerFoot > 0)
					{
						// Input has no toes; synthesize a forward fan as fallback.
						EmitToes(Tip.Key, Tip.Value, Prefix);
					}
				}

				// -- 8. Tail. Params.TailJointCount == 0: use input tail bones at their CompSpace
				//     positions. > 0: arc-length resample. The tail tip's
				//     EmitSubtree uses the spike-filtered variant so a club / spike at the end
				//     comes through only if it's a real multi-bone subtree.
				if (bHasTail && !TailChain.Bones.IsEmpty())
				{
					const TArray<int32>& TC = TailChain.Bones;
					const int32 OutCount = (Params.TailJointCount > 0) ? Params.TailJointCount : TC.Num();

					const TArray<FTransform> TailWTMs =
						DataflowSkeletonNodes::BoneNaming::ResampleChainArcLength(Graph, TC, OutCount);

					int32      CurIdx = PelvisIdx;
					FTransform CurWTM = PelvisWTM;
					for (int32 k = 0; k < TailWTMs.Num(); ++k)
					{
						CurIdx = Emit(FString::Printf(TEXT("tail_%02d"), k + 1), TailWTMs[k], &CurWTM, CurIdx);
						CurWTM = TailWTMs[k];
					}
					EmitSubtreeNoSpikes(TC.Last(), CurIdx, CurWTM);
				}

				// -- 9. Report input branches that vanished: neither renamed, discarded with a
				//     warning, emitted under their input names, nor dropped as spikes. EmitSubtree
				//     only runs at chain tips, so a real branch off an interior chain bone is lost
				//     silently otherwise. Spike-sized branches stay quiet, as on the spine.
				TArray<TPair<int32, int32>> Lost;	// (branch root, bone count)
				int32 NumLostBones = 0;
				for (int32 Bone = 0; Bone < NumBones; ++Bone)
				{
					const int32 Parent = RefBoneInfo[Bone].ParentIndex;
					if (Emitter.IsAccounted(Bone) || (Parent != INDEX_NONE && !Emitter.IsAccounted(Parent)))
					{
						continue;	// Accounted for, or counted under the root of its lost branch.
					}
					// Count only the unaccounted bones below this root. An accounted bone stops the
					// walk: anything lost beneath it is the root of its own lost branch.
					int32 Size = 0;
					TArray<int32> Stack = { Bone };
					while (!Stack.IsEmpty())
					{
						const int32 Cur = Stack.Pop();
						++Size;
						for (const int32 Child : BoneChildren[Cur])
						{
							if (!Emitter.IsAccounted(Child))
							{
								Stack.Add(Child);
							}
						}
					}
					if (Size <= Params.SpikeMaxBoneCount)
					{
						continue;
					}
					Lost.Add({ Bone, Size });
					NumLostBones += Size;
				}
				if (!Lost.IsEmpty())
				{
					// Name only the largest few so a spiky input does not produce an unreadable warning.
					constexpr int32 MaxNamed = 5;
					Lost.Sort([](const TPair<int32, int32>& A, const TPair<int32, int32>& B)
					{
						return A.Value > B.Value;
					});
					TArray<FString> Named;
					for (int32 i = 0; i < FMath::Min(Lost.Num(), MaxNamed); ++i)
					{
						Named.Add(FString::Printf(TEXT("'%s' (%d bones)"), *RefBoneInfo[Lost[i].Key].Name.ToString(), Lost[i].Value));
					}
					const FString More = (Lost.Num() > MaxNamed)
						? FString::Printf(TEXT(" and %d more"), Lost.Num() - MaxNamed)
						: FString();
					Diag.Warnf(FString::Printf(
						TEXT("%d input bones in %d branch(es) were dropped without being named or emitted: %s%s. ")
						TEXT("Usually they hang off the middle of a chain, where branches are not kept."),
						NumLostBones, Lost.Num(), *FString::Join(Named, TEXT(", ")), *More));
				}

			} // FReferenceSkeletonModifier destructor commits RebuildRefSkeleton here.
			return true;
		}
	}
}
