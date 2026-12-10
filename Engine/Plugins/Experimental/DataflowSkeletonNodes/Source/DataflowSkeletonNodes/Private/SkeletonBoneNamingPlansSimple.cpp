// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletonBoneNamingPlansSimple.h"

#include "SkeletonBoneNamingCore.h"
#include "SkeletonDataflowUtils.h"
#include "Dataflow/DataflowSkeleton.h"
#include "Animation/Skeleton.h"
#include "Algo/Reverse.h"

namespace DataflowSkeletonNodes
{
	namespace BoneNaming
	{
		// ------------------------- Biped -------------------------

		namespace BipedConform
		{
			/** One slot in the template rig that this plan knows how to fill. */
			enum class ESlotKind : uint8
			{
				Root,
				Pelvis,
				Spine,
				Neck,
				Head,
				ArmLeft,
				ArmRight,
				LegLeft,
				LegRight
			};

			struct FSlot
			{
				int32     TemplateBone = INDEX_NONE;
				ESlotKind Kind         = ESlotKind::Root;
				/** Position within its chain, 0-based. Unused for the single-bone slots. */
				int32     ChainIndex   = 0;
			};

			/** Matches NN in a name like spine_04, or INDEX_NONE when the name does not fit Prefix_NN. */
			static int32 ParseNumberedSuffix(const FString& Name, const FString& Prefix)
			{
				if (!Name.StartsWith(Prefix, ESearchCase::IgnoreCase))
				{
					return INDEX_NONE;
				}
				const FString Tail = Name.RightChop(Prefix.Len());
				if (Tail.IsEmpty() || !Tail.IsNumeric())
				{
					return INDEX_NONE;
				}
				return FCString::Atoi(*Tail);
			}

			/**
			 * Resolves the template's core biped slots by name. Everything outside this set - twist
			 * bones, fingers, IK markers - is intentionally not resolved and so gets skipped.
			 *
			 * Chain lengths are whatever the template declares: a template with spine_01..03 produces
			 * three spine slots, not the five SK_Mannequin happens to have.
			 */
			static void ResolveTemplateSlots(const FReferenceSkeleton& TemplateRef, TArray<FSlot>& OutSlots)
			{
				const TArray<FMeshBoneInfo>& Info = TemplateRef.GetRefBoneInfo();

				// Gather numbered chains first so they can be ordered by their index.
				TArray<TPair<int32, int32>> SpineBones;	// (number, template bone)
				TArray<TPair<int32, int32>> NeckBones;

				for (int32 Index = 0; Index < Info.Num(); ++Index)
				{
					const FString Name = Info[Index].Name.ToString().ToLower();

					const int32 SpineNum = ParseNumberedSuffix(Name, TEXT("spine_"));
					if (SpineNum != INDEX_NONE)
					{
						SpineBones.Add({ SpineNum, Index });
						continue;
					}
					const int32 NeckNum = ParseNumberedSuffix(Name, TEXT("neck_"));
					if (NeckNum != INDEX_NONE)
					{
						NeckBones.Add({ NeckNum, Index });
						continue;
					}

					if (Name == TEXT("root"))
					{
						OutSlots.Add({ Index, ESlotKind::Root, 0 });
					}
					else if (Name == TEXT("pelvis"))
					{
						OutSlots.Add({ Index, ESlotKind::Pelvis, 0 });
					}
					else if (Name == TEXT("head"))
					{
						OutSlots.Add({ Index, ESlotKind::Head, 0 });
					}
					else
					{
						// Arm and leg chains are fixed-order, so position in the chain comes from the name.
						struct FLimbEntry
						{
							const TCHAR* Core;
							int32 ChainIndex;
							bool bArm;
						};
						static const FLimbEntry LimbEntries[] =
						{
							{ TEXT("clavicle"), 0, true  },
							{ TEXT("upperarm"), 1, true  },
							{ TEXT("lowerarm"), 2, true  },
							{ TEXT("hand"),     3, true  },
							{ TEXT("thigh"),    0, false },
							{ TEXT("calf"),     1, false },
							{ TEXT("foot"),     2, false },
							{ TEXT("ball"),     3, false }
						};

						for (const FLimbEntry& Entry : LimbEntries)
						{
							// Exact core plus a single side marker, so lowerarm_twist_01_l never matches.
							const FString Core = Entry.Core;
							const bool bLeft  = (Name == Core + TEXT("_l"));
							const bool bRight = (Name == Core + TEXT("_r"));
							if (!bLeft && !bRight)
							{
								continue;
							}
							const ESlotKind Kind = Entry.bArm
								? (bLeft ? ESlotKind::ArmLeft : ESlotKind::ArmRight)
								: (bLeft ? ESlotKind::LegLeft : ESlotKind::LegRight);
							OutSlots.Add({ Index, Kind, Entry.ChainIndex });
							break;
						}
					}
				}

				SpineBones.Sort([](const TPair<int32,int32>& A, const TPair<int32,int32>& B)
				{
					return A.Key < B.Key;
				});
				NeckBones.Sort([](const TPair<int32,int32>& A, const TPair<int32,int32>& B)
				{
					return A.Key < B.Key;
				});
				for (int32 i = 0; i < SpineBones.Num(); ++i)
				{
					OutSlots.Add({ SpineBones[i].Value, ESlotKind::Spine, i });
				}
				for (int32 i = 0; i < NeckBones.Num(); ++i)
				{
					OutSlots.Add({ NeckBones[i].Value, ESlotKind::Neck, i });
				}
			}
		}

		/**
		 * Walks inward from a leaf until a bone whose degree is not 2 - a branch point or another
		 * leaf. Returns the chain ordered ROOT-FIRST (attachment side first, tip last); OutAttachment
		 * receives the branch bone, which is NOT part of the chain.
		 */
		static TArray<int32> WalkInwardFromLeaf(const FSkeletonGraph& Graph, int32 Leaf,
			int32 SpikeMaxBoneCount, int32& OutAttachment)
		{
			OutAttachment = INDEX_NONE;
			TArray<int32> TipFirst;
			if (Graph.Adj[Leaf].IsEmpty())
			{
				return TipFirst;
			}

			int32 Cur  = Leaf;
			int32 Prev = INDEX_NONE;
			while (Cur != INDEX_NONE)
			{
				TipFirst.Add(Cur);
				// Follow the LARGEST subtree, so the walk stays on the limb's main line instead
				// of wandering into a twist stub at the first opportunity.
				int32 Next     = INDEX_NONE;
				int32 BestSize = -1;
				for (const int32 Nb : Graph.Adj[Cur])
				{
					if (Nb == Prev)
					{
						continue;
					}
					const int32 Size = SubtreeSize(Graph, Nb, Cur);
					if (Size > BestSize)
					{
						BestSize = Size;
						Next = Nb;
					}
				}
				if (Next == INDEX_NONE)
				{
					break;
				}
				// Stop only at a genuine branch (3+ substantial neighbors). Effective degree is
				// used rather than raw so twist stubs do not end the walk, and the test is ">= 3"
				// rather than "!= 2" because near a chain's tip the one remaining neighbor is a
				// small subtree that gets discounted, which would otherwise halt immediately.
				if (EffectiveDegree(Graph, Next, SpikeMaxBoneCount) >= 3)
				{
					OutAttachment = Next;	// branch point: stop before it
					break;
				}
				Prev = Cur;
				Cur  = Next;
			}

			Algo::Reverse(TipFirst);
			return TipFirst;	// now root-first
		}

		/**
		 * Bones with exactly one neighbor, excluding the UE rig markers that are extremities
		 * geometrically but not anatomically. ik_foot_l sits ON the floor, so without this it
		 * wins the "lowest extremity" test over the actual foot.
		 */
		static TArray<int32> FindLeaves(const FSkeletonGraph& Graph)
		{
			TArray<int32> Leaves;
			for (int32 i = 0; i < Graph.NumBones; ++i)
			{
				if (Graph.Adj[i].Num() != 1)
				{
					continue;
				}
				const FString Name = Graph.NameOf(i).ToLower();
				if (Name.StartsWith(TEXT("ik_")) || Name == TEXT("interaction")
					|| Name == TEXT("center_of_mass"))
				{
					continue;
				}
				Leaves.Add(i);
			}
			return Leaves;
		}

		/** A limb chain this short is a twist or helper stub, not a leg or an arm. */
		static constexpr int32 MinLimbChainLength = 3;

		/**
		 * Cuts a limb chain at its most distal branch point - the wrist, where the fingers split
		 * off, or the ankle, where the toes do. Returns the index cut to, or INDEX_NONE if the
		 * chain had no branch and was left alone.
		 *
		 * Without this the chain runs straight through the wrist and ends on a fingertip, so the
		 * hand slot - sampled at fraction 1.0 - lands on a finger.
		 *
		 * Deliberately uses RAW adjacency rather than EffectiveDegree. Finger stubs being small is
		 * precisely what identifies the wrist, so discounting them as spikes (which is what
		 * WalkInwardFromLeaf does, and why it walks past) defeats the purpose. Index 0 is skipped
		 * because its off-chain neighbor is the attachment point, not a branch.
		 */
		static int32 TruncateAtMostDistalBranch(const FSkeletonGraph& Graph, TArray<int32>& Chain)
		{
			const TSet<int32> ChainSet(Chain);
			for (int32 i = Chain.Num() - 1; i >= 1; --i)
			{
				bool bHasOffChainNeighbor = false;
				for (const int32 Nb : Graph.Adj[Chain[i]])
				{
					if (!ChainSet.Contains(Nb))
					{
						bHasOffChainNeighbor = true;
						break;
					}
				}
				if (!bHasOffChainNeighbor)
				{
					continue;
				}
				if (i < Chain.Num() - 1)
				{
					Chain.SetNum(i + 1);
					return i;
				}
				return INDEX_NONE;	// already ends at the branch; nothing to cut
			}
			return INDEX_NONE;
		}

		/**
		 * Makes a left/right pair exact counterparts about an arbitrary mirror plane.
		 *
		 * SymmetrizeTransformPair in the core cannot be used here: it mirrors in Y about the origin,
		 * which suits the hubbed plans' body-along-X convention but not a biped, whose lateral axis
		 * is whichever way its feet separate and whose midline is wherever the source mesh sits.
		 */
		static void SymmetrizeAcrossPlane(const FVector& PlanePoint, const FVector& PlaneNormal,
			TArray<FTransform>& Left, TArray<FTransform>& Right)
		{
			const FVector Normal = PlaneNormal.GetSafeNormal();
			if (Normal.IsNearlyZero())
			{
				return;
			}

			auto Reflect = [&PlanePoint, &Normal](const FVector& P)
			{
				return P - 2.0 * FVector::DotProduct(P - PlanePoint, Normal) * Normal;
			};

			const int32 Count = FMath::Min(Left.Num(), Right.Num());
			for (int32 i = 0; i < Count; ++i)
			{
				const FVector Averaged =
					(Left[i].GetLocation() + Reflect(Right[i].GetLocation())) * 0.5;
				Left[i].SetLocation(Averaged);
				Right[i].SetLocation(Reflect(Averaged));
			}
		}

		/**
		 * Everything the biped plans infer from the input's shape alone, with no template involved.
		 *
		 * Shared rather than copied: wrist truncation, pelvis location, arm-pair selection and
		 * lateral-sign anchoring are all subtle, and a second copy would mean fixing every future
		 * bug twice.
		 */
		struct FBipedAnatomy
		{
			int32 PelvisBone = INDEX_NONE;
			int32 ChestBone  = INDEX_NONE;
			int32 HeadTip    = INDEX_NONE;

			TArray<int32> SpinePath;		// pelvis -> head, inclusive
			TArray<int32> ArmChainLeft;
			TArray<int32> ArmChainRight;
			TArray<int32> LegChainLeft;
			TArray<int32> LegChainRight;

			/** Horizontal unit vector pointing to the body's LEFT, per the caller's reference. */
			FVector LateralVec = FVector::ZeroVector;

			float SkeletonMinZ  = 0.f;
			float SkeletonZSpan = 1.f;

			/** Bounding extent of all input bones. The conform scales template offsets per axis by it. */
			FVector Extent = FVector::ZeroVector;

			/** True when no mirrored arm pair attached to the spine; chest fell back to the spine top. */
			bool bArmsMissing = false;
		};

		/**
		 * @param PreferredLeftDir  Which way "left" points. The feet fix the lateral AXIS but not
		 *   its sign - which foot came out of the height sort first is arbitrary - and the sign has
		 *   to be settled HERE because the left/right chain assignment below depends on it. The
		 *   conform passes the template's own thigh_l-minus-thigh_r; the naming plan passes a
		 *   convention. Pass zero to keep the raw axis.
		 */
		static bool DetectBipedAnatomy(const FSkeletonGraph& Graph, int32 SpikeMaxBoneCount,
			const FVector& PreferredLeftDir, FBipedAnatomy& Out, const FPlanDiagnostics& Diag)
		{
			// -- Biped-specific detection ----------------------------------------
			// Degree-based hub finding cannot be used here: on a humanoid the highest-degree bones are
			// the HANDS, because each carries five finger chains. That made the detected "spine" run
			// hand-to-hand across the shoulders and every limb slot failed to fill.
			//
			// A biped is a known, vertical shape, so use that instead: the feet are the lowest
			// extremities, the head is the highest, and the limbs are mirrored about the line between
			// the feet.
			const TArray<int32> Leaves = FindLeaves(Graph);
			if (Leaves.Num() < 3)
			{
				Diag.Warnf(FString::Printf(
					TEXT("input has only %d extremities - not enough to identify a biped (need feet and a head)."),
					Leaves.Num()));
				return false;
			}

			float SkeletonMinZ  = 0.f;
			float SkeletonZSpan = 1.f;
			GetSkeletonZRange(Graph, SkeletonMinZ, SkeletonZSpan);

			// Head: highest leaf.
			int32 HeadTip = Leaves[0];
			for (const int32 Leaf : Leaves)
			{
				if (Graph.Pos[Leaf].Z > Graph.Pos[HeadTip].Z)
				{
					HeadTip = Leaf;
				}
			}

			// Feet: the lowest leaf, then the lowest leaf far enough away horizontally to be the OTHER
			// foot rather than a second toe on the same one.
			TArray<int32> ByHeight = Leaves;
			ByHeight.Sort([&Graph](int32 A, int32 B)
			{
				return Graph.Pos[A].Z < Graph.Pos[B].Z;
			});

			FVector Extent = FVector::ZeroVector;
			{
				FBox Bounds(ForceInit);
				for (int32 i = 0; i < Graph.NumBones; ++i)
				{
					Bounds += Graph.Pos[i];
				}
				Extent = Bounds.GetSize();
			}
			const float MinFootSeparation = 0.10f * FMath::Max3(Extent.X, Extent.Y, 1.0);

			// Only extremities whose inward walk is limb-length can be a foot: a twist stub is
			// an extremity too, and on a full UE skeleton there are dozens of them.
			auto IsLimbExtremity = [&Graph, SpikeMaxBoneCount](int32 Leaf)
			{
				int32 Attach = INDEX_NONE;
				const TArray<int32> Chain = WalkInwardFromLeaf(Graph, Leaf, SpikeMaxBoneCount, Attach);
				return Chain.Num() >= MinLimbChainLength && Attach != INDEX_NONE;
			};

			int32 FootA = INDEX_NONE;
			for (int32 i = 0; i < ByHeight.Num(); ++i)
			{
				if (IsLimbExtremity(ByHeight[i]))
				{
					FootA = ByHeight[i];
					break;
				}
			}
			if (FootA == INDEX_NONE)
			{
				Diag.Warnf(TEXT("no extremity has a limb-length chain - cannot identify the legs."));
				return false;
			}

			int32 FootB = INDEX_NONE;
			for (int32 i = 0; i < ByHeight.Num(); ++i)
			{
				if (ByHeight[i] == FootA || !IsLimbExtremity(ByHeight[i]))
				{
					continue;
				}
				const FVector Delta = Graph.Pos[ByHeight[i]] - Graph.Pos[FootA];
				const float HorizDist = static_cast<float>(FVector(Delta.X, Delta.Y, 0.0).Size());
				if (HorizDist >= MinFootSeparation)
				{
					FootB = ByHeight[i];
					break;
				}
			}
			if (FootB == INDEX_NONE)
			{
				Diag.Warnf(TEXT("could not find two laterally separated foot extremities."));
				return false;
			}

			// The feet define the lateral AXIS unambiguously, but not its sign: which foot came out
			// of the height sort first is arbitrary, so taking the difference as-is makes left/right
			// a coin flip. Orient it to the caller's reference, otherwise the whole skeleton comes
			// out mirrored - every _l bone on the _r side, which only shows up much later as, say,
			// the IK markers sitting on the wrong hands.
			const FVector FootDelta = Graph.Pos[FootA] - Graph.Pos[FootB];
			FVector LateralVec = FVector(FootDelta.X, FootDelta.Y, 0.0).GetSafeNormal();
			{
				const FVector Reference =
					FVector(PreferredLeftDir.X, PreferredLeftDir.Y, 0.0).GetSafeNormal();
				if (!Reference.IsNearlyZero()
					&& FVector::DotProduct(LateralVec, Reference) < 0.0)
				{
					LateralVec = -LateralVec;
				}
			}

			Diag.Infof(FString::Printf(
				TEXT("extremities: footA='%s' (Z=%.1f)  footB='%s' (Z=%.1f)  head='%s' (Z=%.1f)  "
					 "minSep=%.2f  extent=(%.1f, %.1f, %.1f)"),
				*Graph.NameOf(FootA), Graph.Pos[FootA].Z,
				*Graph.NameOf(FootB), Graph.Pos[FootB].Z,
				*Graph.NameOf(HeadTip), Graph.Pos[HeadTip].Z,
				MinFootSeparation, Extent.X, Extent.Y, Extent.Z));

			int32 LegAttachA = INDEX_NONE;
			int32 LegAttachB = INDEX_NONE;
			TArray<int32> LegChainA = WalkInwardFromLeaf(Graph, FootA, SpikeMaxBoneCount, LegAttachA);
			TArray<int32> LegChainB = WalkInwardFromLeaf(Graph, FootB, SpikeMaxBoneCount, LegAttachB);

			Diag.Infof(FString::Printf(
				TEXT("leg walks: A chain=%d attach='%s'   B chain=%d attach='%s'"),
				LegChainA.Num(),
				LegAttachA == INDEX_NONE ? TEXT("(none)") : *Graph.NameOf(LegAttachA),
				LegChainB.Num(),
				LegAttachB == INDEX_NONE ? TEXT("(none)") : *Graph.NameOf(LegAttachB)));

			// Pelvis: where the legs meet. When they attach at different bones, take the path between
			// them and use its midpoint-ish lower end.
			int32 PelvisBone = LegAttachA;
			if (LegAttachA == INDEX_NONE)
			{
				PelvisBone = LegAttachB;
			}
			else if (LegAttachB != INDEX_NONE && LegAttachA != LegAttachB)
			{
				const TArray<int32> Between = BfsSpine(Graph, LegAttachA, LegAttachB);
				PelvisBone = Between.IsEmpty() ? LegAttachA : Between[Between.Num() / 2];
			}
			if (PelvisBone == INDEX_NONE)
			{
				Diag.Warnf(TEXT("could not locate the pelvis from the leg attachments."));
				return false;
			}

			// Spine path: pelvis up to the head.
			const TArray<int32> SpinePath = BfsSpine(Graph, PelvisBone, HeadTip);
			const TSet<int32>   SpineSet(SpinePath);

			// Arms: among the remaining extremities, the mirrored pair attaching highest on the spine
			// path. Walking inward stops at the first branch point, which for an arm is the shoulder.
			struct FArmCandidate
			{
				TArray<int32> Chain;
				int32 Attach       = INDEX_NONE;
				int32 SpineIndex   = INDEX_NONE;
				float SignedLateral = 0.f;
			};
			TArray<int32> ArmStarts = Leaves;
			for (int32 i = 0; i < Graph.NumBones; ++i)
			{
				if (!SpineSet.Contains(i) && EffectiveDegree(Graph, i, SpikeMaxBoneCount) >= 3)
				{
					ArmStarts.AddUnique(i);
				}
			}

			TArray<FArmCandidate> ArmCandidates;
			for (const int32 Leaf : ArmStarts)
			{
				if (Leaf == FootA || Leaf == FootB || Leaf == HeadTip)
				{
					continue;
				}
				FArmCandidate Cand;
				Cand.Chain = WalkInwardFromLeaf(Graph, Leaf, SpikeMaxBoneCount, Cand.Attach);
				if (Cand.Chain.Num() < MinLimbChainLength || Cand.Attach == INDEX_NONE)
				{
					continue;	// twist or helper stub, not an arm
				}
				Cand.SpineIndex = SpinePath.IndexOfByKey(Cand.Attach);
				if (Cand.SpineIndex == INDEX_NONE)
				{
					continue;	// not attached to the spine: a finger, a stub, something else
				}
				Cand.SignedLateral = static_cast<float>(FVector::DotProduct(
					Graph.Pos[Cand.Chain[0]] - Graph.Pos[Cand.Attach], LateralVec));
				ArmCandidates.Add(MoveTemp(Cand));
			}

			// Highest attachment first, so the shoulder pair wins over anything lower on the spine.
			ArmCandidates.Sort([](const FArmCandidate& A, const FArmCandidate& B)
			{
				return A.SpineIndex > B.SpineIndex;
			});

			TArray<int32> ArmChainLeft;
			TArray<int32> ArmChainRight;
			int32 ChestBone = INDEX_NONE;
			for (int32 i = 0; i < ArmCandidates.Num() && ChestBone == INDEX_NONE; ++i)
			{
				for (int32 j = i + 1; j < ArmCandidates.Num(); ++j)
				{
					const bool bOppositeSides =
						(ArmCandidates[i].SignedLateral > 0.f) != (ArmCandidates[j].SignedLateral > 0.f);
					if (!bOppositeSides)
					{
						continue;
					}
					const FArmCandidate& Pos = (ArmCandidates[i].SignedLateral > 0.f)
						? ArmCandidates[i] : ArmCandidates[j];
					const FArmCandidate& Neg = (ArmCandidates[i].SignedLateral > 0.f)
						? ArmCandidates[j] : ArmCandidates[i];
					ArmChainLeft  = Pos.Chain;
					ArmChainRight = Neg.Chain;
					ChestBone = SpinePath[FMath::Max(Pos.SpineIndex, Neg.SpineIndex)];
					break;
				}
			}
			bool bArmsMissing = false;
			if (ChestBone == INDEX_NONE)
			{
				// No arm pair: fall back to the top of the spine so the spine and neck still fill.
				ChestBone = SpinePath.Num() >= 2 ? SpinePath[SpinePath.Num() - 2] : SpinePath.Last();
				bArmsMissing = true;
				Diag.Warnf(TEXT("no mirrored arm pair found attaching to the spine - the arm bones will fall back."));
			}

			// Legs: order so the +lateral side is 'left', matching the template's _l naming.
			const float LegALateral = static_cast<float>(FVector::DotProduct(
				Graph.Pos[LegChainA.IsEmpty() ? FootA : LegChainA[0]] - Graph.Pos[PelvisBone], LateralVec));
			TArray<int32> LegChainLeft  = (LegALateral > 0.f) ? LegChainA : LegChainB;
			TArray<int32> LegChainRight = (LegALateral > 0.f) ? LegChainB : LegChainA;

			Diag.Infof(FString::Printf(
				TEXT("detected: pelvis='%s' chest='%s' head='%s'; spinePath=%d; ")
				TEXT("legs=%d/%d arms=%d/%d; %d extremities"),
				*Graph.NameOf(PelvisBone), *Graph.NameOf(ChestBone), *Graph.NameOf(HeadTip),
				SpinePath.Num(),
				LegChainLeft.Num(), LegChainRight.Num(), ArmChainLeft.Num(), ArmChainRight.Num(),
				Leaves.Num()));

			// Cut each limb at its most distal branch so the chain ends at the wrist or ankle
			// rather than running on into a finger or a toe.
			auto TruncateAndReport = [&Graph, &Diag](const TCHAR* Label, TArray<int32>& Chain)
			{
				if (Chain.IsEmpty())
				{
					Diag.Infof(FString::Printf(TEXT("  %s chain: EMPTY"), Label));
					return;
				}
				const int32 Before = Chain.Num();
				const int32 CutAt  = TruncateAtMostDistalBranch(Graph, Chain);
				if (CutAt == INDEX_NONE)
				{
					Diag.Infof(FString::Printf(TEXT("  %s chain: %d bones, tip='%s' (no branch to cut)"),
						Label, Chain.Num(), *Graph.NameOf(Chain.Last())));
				}
				else
				{
					Diag.Infof(FString::Printf(
						TEXT("  %s chain: %d bones (cut from %d at branch '%s' - dropped %d tip bone(s))"),
						Label, Chain.Num(), Before, *Graph.NameOf(Chain.Last()), Before - Chain.Num()));
				}
			};
			TruncateAndReport(TEXT("armL"), ArmChainLeft);
			TruncateAndReport(TEXT("armR"), ArmChainRight);
			TruncateAndReport(TEXT("legL"), LegChainLeft);
			TruncateAndReport(TEXT("legR"), LegChainRight);

			Out.PelvisBone    = PelvisBone;
			Out.ChestBone     = ChestBone;
			Out.HeadTip       = HeadTip;
			Out.SpinePath     = SpinePath;
			Out.ArmChainLeft  = MoveTemp(ArmChainLeft);
			Out.ArmChainRight = MoveTemp(ArmChainRight);
			Out.LegChainLeft  = MoveTemp(LegChainLeft);
			Out.LegChainRight = MoveTemp(LegChainRight);
			Out.LateralVec    = LateralVec;
			Out.SkeletonMinZ  = SkeletonMinZ;
			Out.SkeletonZSpan = SkeletonZSpan;
			Out.Extent        = Extent;
			Out.bArmsMissing  = bArmsMissing;
			return true;
		}

		bool RunBipedPlan(const FBipedPlanParams& Params, const FDataflowSkeleton& InSkeleton,
			FDataflowSkeleton& OutSkeleton, const FPlanDiagnostics& Diag)
		{
			using namespace BipedConform;

			if (!Params.TemplateSkeleton)
			{
				Diag.Warnf(TEXT("Biped plan needs a TemplateSkeleton to conform to - nothing emitted."));
				return false;
			}

			FSkeletonGraph Graph;
			if (!Graph.Build(InSkeleton, /*MinBones=*/2))
			{
				return false;
			}

			const FReferenceSkeleton&    TemplateRef  = Params.TemplateSkeleton->GetReferenceSkeleton();
			const TArray<FMeshBoneInfo>& TemplateInfo = TemplateRef.GetRefBoneInfo();

			FSkeletonGraph TemplateGraph;
			if (!TemplateGraph.BuildFromReferenceSkeleton(TemplateRef, /*MinBones=*/2))
			{
				Diag.Warnf(TEXT("template skeleton has fewer than two bones."));
				return false;
			}

			TArray<FSlot> Slots;
			ResolveTemplateSlots(TemplateRef, Slots);
			if (Slots.IsEmpty())
			{
				Diag.Warnf(FString::Printf(
					TEXT("template '%s' has none of the expected biped bone names (pelvis, spine_NN, thigh_l, ...)"),
					*Params.TemplateSkeleton->GetName()));
				return false;
			}

			// Which way is left, per the TEMPLATE's own thigh_l/thigh_r. Detection fixes the
			// lateral axis's sign against this, so the conformed skeleton cannot come out mirrored.
			FVector PreferredLeftDir = FVector::ZeroVector;
			{
				int32 TemplateLegLeft  = INDEX_NONE;
				int32 TemplateLegRight = INDEX_NONE;
				for (const FSlot& Slot : Slots)
				{
					if (Slot.ChainIndex != 0)
					{
						continue;
					}
					if (Slot.Kind == ESlotKind::LegLeft)
					{
						TemplateLegLeft = Slot.TemplateBone;
					}
					else if (Slot.Kind == ESlotKind::LegRight)
					{
						TemplateLegRight = Slot.TemplateBone;
					}
				}
				if (TemplateLegLeft != INDEX_NONE && TemplateLegRight != INDEX_NONE)
				{
					PreferredLeftDir =
						TemplateGraph.CompSpace[TemplateLegLeft].GetLocation()
						- TemplateGraph.CompSpace[TemplateLegRight].GetLocation();
				}
			}

			FBipedAnatomy Anatomy;
			if (!DetectBipedAnatomy(Graph, Params.SpikeMaxBoneCount, PreferredLeftDir, Anatomy, Diag))
			{
				return false;
			}

			const int32   PelvisBone    = Anatomy.PelvisBone;
			const int32   ChestBone     = Anatomy.ChestBone;
			const int32   HeadTip       = Anatomy.HeadTip;
			const TArray<int32>& SpinePath = Anatomy.SpinePath;
			TArray<int32> ArmChainLeft  = Anatomy.ArmChainLeft;
			TArray<int32> ArmChainRight = Anatomy.ArmChainRight;
			TArray<int32> LegChainLeft  = Anatomy.LegChainLeft;
			TArray<int32> LegChainRight = Anatomy.LegChainRight;
			const FVector LateralVec    = Anatomy.LateralVec;
			const float   SkeletonMinZ  = Anatomy.SkeletonMinZ;
			const float   SkeletonZSpan = Anatomy.SkeletonZSpan;
			const FVector Extent        = Anatomy.Extent;

			// -- Fill slots at the TEMPLATE's arc-length fractions ----------------------
			// Anatomical joints are not evenly spaced: even spacing puts a leg's four joints at
			// 0/33/67/100%, landing the ankle well above where it belongs. Sampling at the template's
			// own fractions places each joint where the template says it goes.
			auto TemplateChainOf = [&Slots, &TemplateGraph](ESlotKind Kind, TArray<int32>& OutBones)
			{
				TArray<TPair<int32, int32>> Ordered;	// (ChainIndex, template bone)
				for (const FSlot& Slot : Slots)
				{
					if (Slot.Kind == Kind)
					{
						Ordered.Add({ Slot.ChainIndex, Slot.TemplateBone });
					}
				}
				Ordered.Sort([](const TPair<int32,int32>& A, const TPair<int32,int32>& B)
				{
					return A.Key < B.Key;
				});
				OutBones.Reset();
				for (const TPair<int32,int32>& Entry : Ordered)
				{
					OutBones.Add(Entry.Value);
				}
			};

			// Body-height ratio, needed below to scale the template's attachment offsets. The same
			// value is recomputed as SizeRatio further down for the ride-along bones.
			float TemplateSpanMinZ = 0.f;
			float TemplateSpanZ    = 1.f;
			GetSkeletonZRange(TemplateGraph, TemplateSpanMinZ, TemplateSpanZ);
			const float BodyScale = (TemplateSpanZ > UE_KINDA_SMALL_NUMBER)
				? (SkeletonZSpan / TemplateSpanZ) : 1.f;

			// PER-AXIS scale for the template offsets, not the single height ratio.
			//
			// A character 42% taller is not 42% wider or deeper, and scaling a shoulder's lateral
			// and fore-aft offset by body HEIGHT pushed the shoulders out to the side and back.
			// Measuring each axis against the template's own extent fixes both without touching the
			// vertical result, since the Z ratio is the same number BodyScale already was.
			//
			// Falls back to BodyScale on any axis too thin to measure reliably - a torso is only a
			// few units deep next to a 160-unit height, so a raw ratio there would be noise.
			FVector AxisScale = FVector(BodyScale);
			{
				FBox TemplateBounds(ForceInit);
				for (int32 i = 0; i < TemplateGraph.NumBones; ++i)
				{
					TemplateBounds += TemplateGraph.Pos[i];
				}
				const FVector TemplateExtent = TemplateBounds.GetSize();
				const double  MinMeasurable  = 0.05 * FMath::Max(TemplateSpanZ, 1.f);

				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					if (TemplateExtent[Axis] > MinMeasurable && Extent[Axis] > UE_KINDA_SMALL_NUMBER)
					{
						AxisScale[Axis] = Extent[Axis] / TemplateExtent[Axis];
					}
				}
				Diag.Infof(FString::Printf(
					TEXT("  axis scale: (%.3f, %.3f, %.3f) from extents detected=(%.1f, %.1f, %.1f) ")
					TEXT("template=(%.1f, %.1f, %.1f); height ratio %.3f"),
					AxisScale.X, AxisScale.Y, AxisScale.Z,
					Extent.X, Extent.Y, Extent.Z,
					TemplateExtent.X, TemplateExtent.Y, TemplateExtent.Z, BodyScale));
			}

			// -- The torso is ONE chain, not four ---------------------------------------
			// pelvis, spine_01..N, neck_01..M and head all lie on the single path from the hips to
			// the skull. Sampling them as separate chains made each chain's fraction 0 land on the
			// previous chain's last bone, so pelvis/spine_01, spine_05/neck_01 and neck_02/head came
			// out coincident. Sampling the whole run at once places every joint at the template's own
			// proportion along the torso and cannot produce duplicates.
			TArray<int32> TorsoTemplateBones;
			{
				TArray<int32> SpineBones;
				TArray<int32> NeckBones;
				TemplateChainOf(ESlotKind::Spine, SpineBones);
				TemplateChainOf(ESlotKind::Neck,  NeckBones);
				for (const FSlot& Slot : Slots)
				{
					if (Slot.Kind == ESlotKind::Pelvis)
					{
						TorsoTemplateBones.Add(Slot.TemplateBone);
					}
				}
				TorsoTemplateBones.Append(SpineBones);
				TorsoTemplateBones.Append(NeckBones);
				for (const FSlot& Slot : Slots)
				{
					if (Slot.Kind == ESlotKind::Head)
					{
						TorsoTemplateBones.Add(Slot.TemplateBone);
					}
				}
			}

			TArray<FTransform> TorsoXf;
			if (!TorsoTemplateBones.IsEmpty() && !SpinePath.IsEmpty())
			{
				TArray<float> TorsoFractions;
				GetChainArcFractions(TemplateGraph, TorsoTemplateBones, TorsoFractions);
				TorsoXf = SampleChainAtFractions(Graph, SpinePath, TorsoFractions);

				// One line, not one per joint: enough to confirm the torso landed on the template's
				// own proportions rather than being spread evenly, without flooding the log.
				FString FractionList;
				for (int32 i = 0; i < TorsoTemplateBones.Num(); ++i)
				{
					FractionList += FString::Printf(TEXT("%s%s=%.3f"),
						(i == 0 ? TEXT("") : TEXT(" ")),
						*TemplateInfo[TorsoTemplateBones[i]].Name.ToString(),
						TorsoFractions.IsValidIndex(i) ? TorsoFractions[i] : -1.f);
				}
				Diag.Infof(FString::Printf(TEXT("torso sampled at template fractions: %s"), *FractionList));
			}

			// Emitted position of each torso bone, keyed by template bone. The limbs anchor on
			// these rather than on their raw detected attach bone - see below.
			TMap<int32, FTransform> TorsoWorld;
			for (int32 i = 0; i < TorsoTemplateBones.Num(); ++i)
			{
				if (TorsoXf.IsValidIndex(i))
				{
					TorsoWorld.Add(TorsoTemplateBones[i], TorsoXf[i]);
				}
			}

			// Vertical scale for attachment offsets, measured over the TORSO rather than the whole
			// body. A shoulder girdle's rise above the chest is a torso dimension, and a character
			// whose torso is proportionally shorter than its full height would have its shoulders
			// over-raised by the whole-body ratio. Same reasoning as the per-axis scale: use the
			// ratio of the thing actually being scaled.
			//
			// The two ratios are usually close, so this is the correct basis rather than a large
			// visual change.
			float TorsoScaleZ = AxisScale.Z;
			if (TorsoTemplateBones.Num() >= 2)
			{
				const int32 TmplPelvis = TorsoTemplateBones[0];
				const int32 TmplHead   = TorsoTemplateBones.Last();
				const FTransform* OutPelvis = TorsoWorld.Find(TmplPelvis);
				const FTransform* OutHead   = TorsoWorld.Find(TmplHead);
				if (OutPelvis && OutHead)
				{
					const double TmplTorso =
						TemplateGraph.CompSpace[TmplHead].GetLocation().Z
						- TemplateGraph.CompSpace[TmplPelvis].GetLocation().Z;
					const double OutTorso =
						OutHead->GetLocation().Z - OutPelvis->GetLocation().Z;
					if (TmplTorso > UE_KINDA_SMALL_NUMBER && OutTorso > UE_KINDA_SMALL_NUMBER)
					{
						TorsoScaleZ = static_cast<float>(OutTorso / TmplTorso);
					}
				}
				Diag.Infof(FString::Printf(
					TEXT("  torso vertical scale %.3f (vs whole-body %.3f)"),
					TorsoScaleZ, AxisScale.Z));
			}

			// Lateral and fore-aft from the body's extents; vertical from the torso.
			const FVector AttachScale = FVector(AxisScale.X, AxisScale.Y, TorsoScaleZ);

			// Sample a detected chain at the fractions the equivalent template chain uses, then
			// override the attachment joints.
			//
			// The hip and the shoulder are ATTACHMENT joints, not points along a limb, and
			// arc-length sampling places them badly. In SK_Mannequin the pelvis-to-thigh offset is
			// almost entirely LATERAL - hip width - with very little vertical drop, while the same
			// arc distance measured along a medial leg runs almost entirely DOWNWARD, so sampling
			// sags the thighs below the pelvis. The clavicle has the same problem against the chest.
			//
			// So the attachment joint is taken from the template's own offset, scaled per axis by
			// AttachScale, which preserves the rig's hip width and shoulder placement. Everything
			// distal to it still follows the character's detected geometry.
			//
			// Limbs are filled AFTER the torso because their attachment joint is positioned by the
			// template's offset from its template PARENT - pelvis for a thigh, spine_05 for a
			// clavicle - so it has to be measured from that parent's EMITTED position.
			//
			// The raw detected attach bone is not a substitute: the detected chest bone need not
			// coincide with the emitted spine_05, which comes from torso fraction sampling, and
			// anchoring on it carries that error straight into the shoulders. The legs are
			// unaffected either way, because the emitted pelvis is torso fraction 0, which pins
			// exactly to the detected pelvis bone.
			auto FillFromTemplateFractions = [&TemplateChainOf, &TemplateGraph, &Graph, &TemplateInfo,
				&TorsoWorld, &AttachScale, &Diag, &Params](ESlotKind Kind, int32 AttachBone,
				const TArray<int32>& DetectedChain, TArray<FTransform>& OutXf)
			{
				OutXf.Reset();
				TArray<int32> TemplateChain;
				TemplateChainOf(Kind, TemplateChain);
				if (TemplateChain.IsEmpty() || DetectedChain.IsEmpty())
				{
					return;
				}

				TArray<float> Fractions;
				GetChainArcFractions(TemplateGraph, TemplateChain, Fractions);
				OutXf = SampleChainAtFractions(Graph, DetectedChain, Fractions);

				const int32 TemplateAttach = TemplateInfo[TemplateChain[0]].ParentIndex;
				if (OutXf.IsEmpty() || TemplateAttach == INDEX_NONE)
				{
					return;
				}

				// Prefer the emitted attachment; fall back to the detected bone only if the
				// attachment is not a torso slot.
				FVector AnchorPos;
				if (const FTransform* Emitted = TorsoWorld.Find(TemplateAttach))
				{
					AnchorPos = Emitted->GetLocation();
				}
				else if (AttachBone != INDEX_NONE)
				{
					AnchorPos = Graph.CompSpace[AttachBone].GetLocation();
				}
				else
				{
					return;
				}

				// A medial chain does not reach a limb's root joint: its first sphere sits inside
				// the deltoid or the thigh, below the shoulder or hip the template describes. So
				// any template joint the template places ABOVE where the detected chain actually
				// begins has no counterpart to sample, and is taken from the template's own offset
				// instead. Everything from the first joint inside the detected span onward follows
				// the character's geometry.
				//
				// This is what the hip and the shoulder girdle have in common: the hip offset is
				// mostly lateral, the clavicle and upperarm sit above the chest, and in both cases
				// arc-length sampling walks DOWN the limb instead and drops the joint. The test is
				// on world Z, which is safe here because the whole plan already assumes an upright
				// biped (feet lowest, head highest).
				//
				// Monotone by construction: once a joint falls inside the detected span, every
				// joint beyond it is sampled too.
				const double ChainStartZ = Graph.CompSpace[DetectedChain[0]].GetLocation().Z;
				int32 NumFromTemplate = 0;
				for (int32 i = 0; i < TemplateChain.Num() && i < OutXf.Num(); ++i)
				{
					const FVector TemplateOffset =
						TemplateGraph.CompSpace[TemplateChain[i]].GetLocation()
						- TemplateGraph.CompSpace[TemplateAttach].GetLocation();
					const FVector Predicted = AnchorPos + TemplateOffset * AttachScale;
					if (i > 0 && Predicted.Z <= ChainStartZ)
					{
						break;
					}
					OutXf[i].SetLocation(Predicted);
					++NumFromTemplate;
				}

				Diag.Infof(FString::Printf(
					TEXT("  %s: %d of %d joints from the template's offset (chain starts at Z=%.1f), ")
					TEXT("%d sampled from the detected chain"),
					Kind == ESlotKind::ArmLeft  ? TEXT("armL") :
					Kind == ESlotKind::ArmRight ? TEXT("armR") :
					Kind == ESlotKind::LegLeft  ? TEXT("legL") : TEXT("legR"),
					NumFromTemplate, TemplateChain.Num(), ChainStartZ,
					FMath::Max(0, OutXf.Num() - NumFromTemplate)));

				// Per-joint vertical nudges, in world units, by chain slot. Applied here rather
				// than inside the template-offset loop above so they reach SAMPLED joints too -
				// the elbow, knee and ankle are sampled, and an adjustment confined to the
				// template-offset branch would silently do nothing for them.
				//
				// Before symmetrization, so a non-zero value keeps left and right exact
				// counterparts. Slot order is clavicle/upperarm/lowerarm/hand and
				// thigh/calf/foot/ball; the tip takes no adjustment.
				const bool bIsArm = (Kind == ESlotKind::ArmLeft || Kind == ESlotKind::ArmRight);
				float SlotAdjust[4] = { 0.f, 0.f, 0.f, 0.f };
				if (bIsArm)
				{
					SlotAdjust[0] = Params.ShoulderHeightAdjust;	// clavicle
					SlotAdjust[1] = Params.ShoulderHeightAdjust;	// upperarm
					SlotAdjust[2] = Params.ElbowHeightAdjust;		// lowerarm
				}
				else
				{
					SlotAdjust[0] = Params.HipHeightAdjust;			// thigh
					SlotAdjust[1] = Params.KneeHeightAdjust;		// calf
					SlotAdjust[2] = Params.AnkleHeightAdjust;		// foot
				}

				for (int32 i = 0; i < OutXf.Num() && i < UE_ARRAY_COUNT(SlotAdjust); ++i)
				{
					if (SlotAdjust[i] != 0.f)
					{
						FVector Adjusted = OutXf[i].GetLocation();
						Adjusted.Z += SlotAdjust[i];
						OutXf[i].SetLocation(Adjusted);
					}
				}
			};

			TArray<FTransform> ArmLeftXf;
			TArray<FTransform> ArmRightXf;
			TArray<FTransform> LegLeftXf;
			TArray<FTransform> LegRightXf;
			FillFromTemplateFractions(ESlotKind::ArmLeft,  ChestBone,  ArmChainLeft,   ArmLeftXf);
			FillFromTemplateFractions(ESlotKind::ArmRight, ChestBone,  ArmChainRight,  ArmRightXf);
			FillFromTemplateFractions(ESlotKind::LegLeft,  PelvisBone, LegChainLeft,   LegLeftXf);
			FillFromTemplateFractions(ESlotKind::LegRight, PelvisBone, LegChainRight,  LegRightXf);

			const FTransform PelvisWorld = Graph.CompSpace[PelvisBone];

			if (Params.bSymmetrize)
			{
				// Mirror about the body's own midline, not about X=0: a skeleton derived from a mesh
				// sits wherever the mesh sits, so a plane through the origin would shear the pairs
				// apart rather than square them up.
				SymmetrizeAcrossPlane(PelvisWorld.GetLocation(), LateralVec, ArmLeftXf, ArmRightXf);
				SymmetrizeAcrossPlane(PelvisWorld.GetLocation(), LateralVec, LegLeftXf, LegRightXf);
			}

			// Overall size ratio, used both for the root's ground clearance and for bones with no
			// detected counterpart (twists, fingers, IK markers).
			float TemplateMinZ  = 0.f;
			float TemplateZSpan = 1.f;
			GetSkeletonZRange(TemplateGraph, TemplateMinZ, TemplateZSpan);
			const float SizeRatio = (TemplateZSpan > UE_KINDA_SMALL_NUMBER)
				? (SkeletonZSpan / TemplateZSpan) : 1.f;

			// -- Per-template-bone world transforms -------------------------------
			TMap<int32, FTransform> SlotWorld;
			for (int32 i = 0; i < TorsoTemplateBones.Num(); ++i)
			{
				if (TorsoXf.IsValidIndex(i))
				{
					SlotWorld.Add(TorsoTemplateBones[i], TorsoXf[i]);
				}
			}

			for (const FSlot& Slot : Slots)
			{
				switch (Slot.Kind)
				{
				case ESlotKind::Root:
				{
					// Not derivable from geometry: place it so the feet clear it by the same margin
					// they do in the template. The comparison has to be made between CORE slots, not
					// between raw skeleton minima - the template's IK markers sit at the root's own
					// height and the detected skeleton has nothing matching them, so raw minima would
					// collapse the root onto the toes.
					const int32 TemplateRootBone = Slot.TemplateBone;
					const float TemplateRootZ =
						static_cast<float>(TemplateGraph.CompSpace[TemplateRootBone].GetLocation().Z);

					float LowestCoreZ         = TNumericLimits<float>::Max();
					float LowestTemplateCoreZ = TNumericLimits<float>::Max();
					for (const TPair<int32, FTransform>& Entry : SlotWorld)
					{
						LowestCoreZ = FMath::Min(LowestCoreZ,
							static_cast<float>(Entry.Value.GetLocation().Z));
						LowestTemplateCoreZ = FMath::Min(LowestTemplateCoreZ,
							static_cast<float>(TemplateGraph.CompSpace[Entry.Key].GetLocation().Z));
					}

					FTransform RootXf = FTransform::Identity;
					FVector RootPos = PelvisWorld.GetLocation();
					if (LowestCoreZ < TNumericLimits<float>::Max())
					{
						RootPos.Z = LowestCoreZ - (LowestTemplateCoreZ - TemplateRootZ) * SizeRatio;
					}
					else
					{
						RootPos.Z = SkeletonMinZ;
					}
					RootXf.SetLocation(RootPos);
					SlotWorld.Add(TemplateRootBone, RootXf);
					break;
				}
				case ESlotKind::Pelvis:
				case ESlotKind::Head:
				case ESlotKind::Spine:
				case ESlotKind::Neck:
					break;	// filled above, as one torso chain
				case ESlotKind::ArmLeft:
					if (ArmLeftXf.IsValidIndex(Slot.ChainIndex))
					{
						SlotWorld.Add(Slot.TemplateBone, ArmLeftXf[Slot.ChainIndex]);
					}
					break;
				case ESlotKind::ArmRight:
					if (ArmRightXf.IsValidIndex(Slot.ChainIndex))
					{
						SlotWorld.Add(Slot.TemplateBone, ArmRightXf[Slot.ChainIndex]);
					}
					break;
				case ESlotKind::LegLeft:
					if (LegLeftXf.IsValidIndex(Slot.ChainIndex))
					{
						SlotWorld.Add(Slot.TemplateBone, LegLeftXf[Slot.ChainIndex]);
					}
					break;
				case ESlotKind::LegRight:
					if (LegRightXf.IsValidIndex(Slot.ChainIndex))
					{
						SlotWorld.Add(Slot.TemplateBone, LegRightXf[Slot.ChainIndex]);
					}
					break;
				default:
					break;
				}
			}

			// -- Anchor every non-core bone to its nearest core ancestor ----------------
			// Twists, fingers and IK markers have no detected counterpart, so they have to be carried
			// over from the template. Accumulating their LOCAL transforms does not work: the detected
			// core bones carry the medial skeleton's rotations, which are meaningless, so a child's
			// offset ends up pointing along a world axis instead of down its own limb. Instead each
			// non-core bone is placed by the rigid-plus-uniform-scale frame of its nearest core
			// ancestor, which keeps the template's internal structure intact and merely moves,
			// rotates and resizes it to fit.
			//
			// Note the frame's rotation POSITIONS descendants only - it is never applied to an
			// emitted bone's own orientation. See the emission loop below.
			TArray<int32> NearestCore;
			NearestCore.Init(INDEX_NONE, TemplateInfo.Num());
			for (int32 Bone = 0; Bone < TemplateInfo.Num(); ++Bone)
			{
				const int32 Parent = TemplateInfo[Bone].ParentIndex;
				NearestCore[Bone] = SlotWorld.Contains(Bone)
					? Bone
					: (Parent == INDEX_NONE ? INDEX_NONE : NearestCore[Parent]);
			}

			// A core bone's frame is derived from the segment its descendants extend along: the one
			// running out to its first core child, or - for a chain tip such as hand or ball, which
			// has no core child - the one it arrived on.
			TArray<int32> CoreChild;
			CoreChild.Init(INDEX_NONE, TemplateInfo.Num());
			for (int32 Bone = 0; Bone < TemplateInfo.Num(); ++Bone)
			{
				const int32 Parent = TemplateInfo[Bone].ParentIndex;
				if (!SlotWorld.Contains(Bone) || Parent == INDEX_NONE)
				{
					continue;
				}
				const int32 Anchor = NearestCore[Parent];
				if (Anchor != INDEX_NONE && CoreChild[Anchor] == INDEX_NONE)
				{
					CoreChild[Anchor] = Bone;
				}
			}

			struct FAnchorFrame
			{
				FQuat   Rotation = FQuat::Identity;
				double  Scale    = 1.0;
				FVector TemplateOrigin = FVector::ZeroVector;
				FVector WorldOrigin    = FVector::ZeroVector;

				FVector Apply(const FVector& TemplatePos) const
				{
					return WorldOrigin + Rotation.RotateVector((TemplatePos - TemplateOrigin) * Scale);
				}
			};
			TArray<FAnchorFrame> Frames;
			Frames.SetNum(TemplateInfo.Num());

			// -- Emit EVERY template bone, in template order -------------------------
			// Keeping the full bone set is what lets the result be written into a duplicate of the
			// template USkeleton without losing twists, fingers or IK markers.
			TArray<FTransform> OutputWorld;
			OutputWorld.SetNum(TemplateInfo.Num());
			int32 NumFilled = 0;

			{
				FReferenceSkeletonModifier Mod = OutSkeleton.ModifySkeleton();
				for (int32 Bone = 0; Bone < TemplateInfo.Num(); ++Bone)
				{
					const int32     Parent        = TemplateInfo[Bone].ParentIndex;
					const FTransform TemplateWorld = TemplateGraph.CompSpace[Bone];

					FTransform World;
					if (const FTransform* Detected = SlotWorld.Find(Bone))
					{
						++NumFilled;

						// Pick the segment this bone's descendants follow, in both skeletons.
						int32 SegFrom = INDEX_NONE;
						int32 SegTo   = INDEX_NONE;
						if (CoreChild[Bone] != INDEX_NONE)
						{
							SegFrom = Bone;
							SegTo   = CoreChild[Bone];
						}
						else if (Parent != INDEX_NONE && NearestCore[Parent] != INDEX_NONE)
						{
							SegFrom = NearestCore[Parent];
							SegTo   = Bone;
						}

						FAnchorFrame Frame;
						Frame.TemplateOrigin = TemplateWorld.GetLocation();
						Frame.WorldOrigin    = Detected->GetLocation();
						Frame.Scale          = SizeRatio;

						if (SegFrom != INDEX_NONE && SlotWorld.Contains(SegFrom) && SlotWorld.Contains(SegTo))
						{
							const FVector TemplateSeg =
								TemplateGraph.CompSpace[SegTo].GetLocation()
								- TemplateGraph.CompSpace[SegFrom].GetLocation();
							const FVector DetectedSeg =
								SlotWorld[SegTo].GetLocation() - SlotWorld[SegFrom].GetLocation();

							if (TemplateSeg.SizeSquared() > UE_KINDA_SMALL_NUMBER
								&& DetectedSeg.SizeSquared() > UE_KINDA_SMALL_NUMBER)
							{
								// Minimal rotation only. A medial skeleton carries no usable roll, so
								// any twist about the segment would be invented rather than measured.
								Frame.Rotation = FQuat::FindBetweenVectors(TemplateSeg, DetectedSeg);
								Frame.Scale    = DetectedSeg.Size() / TemplateSeg.Size();
							}
						}
						Frames[Bone] = Frame;

						// Position from detection, orientation from the template UNCHANGED.
						//
						// The frame's rotation is deliberately not applied here. It is a minimal
						// FindBetweenVectors swing, so roll about the segment is arbitrary - on a
						// near-lateral bone like the clavicle that showed up as visible,
						// meaningless twist. Keeping the template's rotation outright also buys an
						// exact invariant: since every world rotation equals the template's, every
						// LOCAL rotation does too, so the output differs from the template in
						// translation only. That is what keeps the Mannequin's animations
						// retargetable and its physics capsules correctly oriented.
						World = FTransform(TemplateWorld.GetRotation(), Detected->GetLocation());
					}
					else
					{
						const int32 Anchor = (Parent == INDEX_NONE) ? INDEX_NONE : NearestCore[Parent];
						if (Anchor == INDEX_NONE)
						{
							World = TemplateWorld;
						}
						else
						{
							// The frame's rotation IS used here, but only to PLACE the bone: it is
							// what keeps twists and fingers riding along a limb that points
							// somewhere different from the template's.
							const FAnchorFrame& Frame = Frames[Anchor];
							World = FTransform(TemplateWorld.GetRotation(),
								Frame.Apply(TemplateWorld.GetLocation()));
						}
					}

					OutputWorld[Bone] = World;
					const FTransform Local = (Parent == INDEX_NONE)
						? World
						: World.GetRelativeTransform(OutputWorld[Parent]);
					Mod.Add(TemplateInfo[Bone], Local);
				}
			} // FReferenceSkeletonModifier destructor commits RebuildRefSkeleton.

			Diag.Infof(FString::Printf(
				TEXT("conformed to '%s': %d template bones emitted, %d of %d core slots filled from the ")
				TEXT("input (sizeRatio=%.3f)"),
				*Params.TemplateSkeleton->GetName(), TemplateInfo.Num(), NumFilled, Slots.Num(), SizeRatio));

			// Hip gap, against the template's own. Thigh joints sagging away from the pelvis are
			// easy to miss by eye, so report the number.
			{
				int32 TemplatePelvis = INDEX_NONE;
				int32 TemplateThigh  = INDEX_NONE;
				for (const FSlot& Slot : Slots)
				{
					if (Slot.Kind == ESlotKind::Pelvis)
					{
						TemplatePelvis = Slot.TemplateBone;
					}
					else if (Slot.Kind == ESlotKind::LegLeft && Slot.ChainIndex == 0)
					{
						TemplateThigh = Slot.TemplateBone;
					}
				}
				if (TemplatePelvis != INDEX_NONE && TemplateThigh != INDEX_NONE
					&& OutputWorld.IsValidIndex(TemplatePelvis) && OutputWorld.IsValidIndex(TemplateThigh))
				{
					float TmplMinZ = 0.f;
					float TmplSpan = 1.f;
					GetSkeletonZRange(TemplateGraph, TmplMinZ, TmplSpan);

					const double TmplGap = (TmplSpan > UE_KINDA_SMALL_NUMBER)
						? (TemplateGraph.CompSpace[TemplatePelvis].GetLocation().Z
							- TemplateGraph.CompSpace[TemplateThigh].GetLocation().Z) / TmplSpan
						: 0.0;
					const double OutGap = (SkeletonZSpan > UE_KINDA_SMALL_NUMBER)
						? (OutputWorld[TemplatePelvis].GetLocation().Z
							- OutputWorld[TemplateThigh].GetLocation().Z) / SkeletonZSpan
						: 0.0;

					Diag.Infof(FString::Printf(
						TEXT("  hip gap (pelvis->thigh, fraction of body height): output %.3f vs ")
						TEXT("template %.3f (delta %+.3f)"),
						OutGap, TmplGap, OutGap - TmplGap));
				}
			}

			// Shoulder heights relative to the chest, against the template's own. In SK_Mannequin
			// the clavicle and upperarm sit ABOVE spine_05; a wrong sign here shows up as drooping
			// shoulders.
			{
				int32 TemplateChest    = INDEX_NONE;
				int32 TemplateClavicle = INDEX_NONE;
				int32 TemplateUpperarm = INDEX_NONE;
				for (const FSlot& Slot : Slots)
				{
					if (Slot.Kind == ESlotKind::ArmLeft && Slot.ChainIndex == 0)
					{
						TemplateClavicle = Slot.TemplateBone;
						TemplateChest    = TemplateInfo[Slot.TemplateBone].ParentIndex;
					}
					else if (Slot.Kind == ESlotKind::ArmLeft && Slot.ChainIndex == 1)
					{
						TemplateUpperarm = Slot.TemplateBone;
					}
				}

				float TmplMinZ = 0.f;
				float TmplSpan = 1.f;
				GetSkeletonZRange(TemplateGraph, TmplMinZ, TmplSpan);

				auto ReportVsChest = [&TemplateChest, &OutputWorld, &TmplSpan, &SkeletonZSpan, &TemplateGraph, &Diag](
					const TCHAR* Label, int32 TemplateBone)
				{
					if (TemplateBone == INDEX_NONE || TemplateChest == INDEX_NONE
						|| !OutputWorld.IsValidIndex(TemplateBone)
						|| !OutputWorld.IsValidIndex(TemplateChest)
						|| TmplSpan <= UE_KINDA_SMALL_NUMBER
						|| SkeletonZSpan <= UE_KINDA_SMALL_NUMBER)
					{
						return;
					}
					const double TmplRise =
						(TemplateGraph.CompSpace[TemplateBone].GetLocation().Z
							- TemplateGraph.CompSpace[TemplateChest].GetLocation().Z) / TmplSpan;
					const double OutRise =
						(OutputWorld[TemplateBone].GetLocation().Z
							- OutputWorld[TemplateChest].GetLocation().Z) / SkeletonZSpan;
					Diag.Infof(FString::Printf(
						TEXT("  %s above chest (fraction of body height): output %+.3f vs ")
						TEXT("template %+.3f (delta %+.3f)"),
						Label, OutRise, TmplRise, OutRise - TmplRise));
				};
				ReportVsChest(TEXT("clavicle"), TemplateClavicle);
				ReportVsChest(TEXT("upperarm"), TemplateUpperarm);
			}

			if (NumFilled < Slots.Num())
			{
				Diag.Warnf(FString::Printf(
					TEXT("%d core slot(s) had no detected counterpart and fell back to the scaled template ")
					TEXT("pose - check the detected pelvis/chest/head above."),
					Slots.Num() - NumFilled));
			}

			return true;
		}

		// ------------------- Biped naming (template-free) -------------------

		bool RunBipedNamingPlan(const FBipedNamingPlanParams& Params,
			const FDataflowSkeleton& InSkeleton, FDataflowSkeleton& OutSkeleton,
			const FPlanDiagnostics& Diag)
		{
			FSkeletonGraph Graph;
			if (!Graph.Build(InSkeleton, /*MinBones=*/2))
			{
				return false;
			}

			// SK_Mannequin puts thigh_l at +X, so that is the convention with no template to
			// compare against. bFlipLeftRight is the escape hatch for a character authored the
			// other way round - getting this wrong mirrors the whole rig.
			const FVector PreferredLeftDir =
				Params.bFlipLeftRight ? FVector(-1.0, 0.0, 0.0) : FVector(1.0, 0.0, 0.0);

			FBipedAnatomy Anatomy;
			if (!DetectBipedAnatomy(Graph, Params.SpikeMaxBoneCount, PreferredLeftDir, Anatomy, Diag))
			{
				return false;
			}

			const int32 ChestIndex = Anatomy.SpinePath.IndexOfByKey(Anatomy.ChestBone);
			if (ChestIndex == INDEX_NONE || Anatomy.SpinePath.Num() < 2)
			{
				Diag.Warnf(TEXT("the detected chest is not on the spine path - nothing emitted."));
				return false;
			}

			// -- Resample every run to its fixed joint count ----------------------
			// ResampleChainArcLength handles N>K, N<K and N==K alike, pinning both endpoints, so
			// a sparse torso gets interpolated joints and a dense one gets decimated. That is what
			// makes "exactly 26" a guarantee rather than a hope.
			//
			// Each limb run is PREFIXED with its attachment before resampling. Without that the
			// clavicle lands on the deltoid: a medial arm chain starts around the armpit, well
			// below the real shoulder, so sampling it alone puts the first joint where the
			// upperarm belongs. Including the chest spreads the four joints across the whole
			// chest-to-wrist run instead.
			auto RunWithAttachment = [](int32 Attachment, const TArray<int32>& Chain)
			{
				TArray<int32> Run;
				Run.Reserve(Chain.Num() + 1);
				Run.Add(Attachment);
				Run.Append(Chain);
				return Run;
			};

			TArray<int32> LowerTorso;
			TArray<int32> UpperTorso;
			for (int32 i = 0; i <= ChestIndex; ++i)
			{
				LowerTorso.Add(Anatomy.SpinePath[i]);
			}
			for (int32 i = ChestIndex; i < Anatomy.SpinePath.Num(); ++i)
			{
				UpperTorso.Add(Anatomy.SpinePath[i]);
			}

			// 6 and 4 because sample 0 is the shared endpoint and gets dropped: pelvis already has
			// its own bone, and spine_05 IS the chest that starts the upper run.
			TArray<FTransform> SpineXf = ResampleChainArcLength(Graph, LowerTorso, 6);
			TArray<FTransform> NeckXf  = ResampleChainArcLength(Graph, UpperTorso, 4);

			auto LimbXf = [&Graph, &RunWithAttachment](int32 Attachment, const TArray<int32>& Chain)
			{
				TArray<FTransform> Out;
				if (!Chain.IsEmpty())
				{
					Out = ResampleChainArcLength(Graph, RunWithAttachment(Attachment, Chain), 5);
					if (!Out.IsEmpty())
					{
						Out.RemoveAt(0);	// the attachment, which has its own bone
					}
				}
				return Out;
			};

			TArray<FTransform> ArmL = LimbXf(Anatomy.ChestBone,  Anatomy.ArmChainLeft);
			TArray<FTransform> ArmR = LimbXf(Anatomy.ChestBone,  Anatomy.ArmChainRight);
			TArray<FTransform> LegL = LimbXf(Anatomy.PelvisBone, Anatomy.LegChainLeft);
			TArray<FTransform> LegR = LimbXf(Anatomy.PelvisBone, Anatomy.LegChainRight);

			if (SpineXf.Num() < 6 || NeckXf.Num() < 4
				|| ArmL.Num() < 4 || ArmR.Num() < 4 || LegL.Num() < 4 || LegR.Num() < 4)
			{
				Diag.Warnf(FString::Printf(
					TEXT("could not fill the full 26-bone set (spine %d/6, neck %d/4, arms %d/%d, ")
					TEXT("legs %d/%d of 4) - nothing emitted."),
					SpineXf.Num(), NeckXf.Num(), ArmL.Num(), ArmR.Num(), LegL.Num(), LegR.Num()));
				return false;
			}

			// Symmetrize BEFORE emitting, about the body's own midline rather than the world
			// origin - a skeleton derived from a mesh sits wherever the mesh sits.
			const FVector PelvisPos = Graph.CompSpace[Anatomy.PelvisBone].GetLocation();
			if (Params.bSymmetrize)
			{
				SymmetrizeAcrossPlane(PelvisPos, Anatomy.LateralVec, ArmL, ArmR);
				SymmetrizeAcrossPlane(PelvisPos, Anatomy.LateralVec, LegL, LegR);
			}

			// -- Emit -------------------------------------------------------------
			int32 NumEmitted = 0;
			{
				// Scoped so FReferenceSkeletonModifier's destructor runs RebuildRefSkeleton BEFORE
				// the caller reads OutSkeleton; until that rebuild runs the skeleton reports 0 bones.
				FReferenceSkeletonModifier Mod = OutSkeleton.ModifySkeleton();
				FEmitter Emitter(Graph, Mod);

				FTransform RootWTM = FTransform::Identity;
				RootWTM.SetLocation(FVector(PelvisPos.X, PelvisPos.Y, Anatomy.SkeletonMinZ));
				const int32 RootIdx = Emitter.Emit(TEXT("root"), RootWTM, nullptr, INDEX_NONE);

				const FTransform PelvisWTM = SpineXf[0];
				const int32 PelvisIdx = Emitter.Emit(TEXT("pelvis"), PelvisWTM, &RootWTM, RootIdx);

				// spine_01..05, with spine_05 landing exactly on the chest so the arms attach there.
				int32      LastIdx = PelvisIdx;
				FTransform LastWTM = PelvisWTM;
				for (int32 i = 1; i <= 5; ++i)
				{
					const FString Name = FString::Printf(TEXT("spine_%02d"), i);
					const int32 Idx = Emitter.Emit(Name, SpineXf[i], &LastWTM, LastIdx);
					LastIdx = Idx;
					LastWTM = SpineXf[i];
				}
				const int32      ChestIdx = LastIdx;
				const FTransform ChestWTM = LastWTM;

				// neck_01, neck_02, head
				for (int32 i = 1; i <= 3; ++i)
				{
					const FString Name = (i == 3)
						? FString(TEXT("head"))
						: FString::Printf(TEXT("neck_%02d"), i);
					const int32 Idx = Emitter.Emit(Name, NeckXf[i], &LastWTM, LastIdx);
					LastIdx = Idx;
					LastWTM = NeckXf[i];
				}

				// UE Mannequin naming: side is a SUFFIX. Every other plan in this module uses an
				// l_/r_ prefix; this one matches the Mannequin so its output needs no renaming to
				// feed SaveSkeletonAsset and the rest of the chain.
				static const TCHAR* ArmNames[4] = { TEXT("clavicle"), TEXT("upperarm"),
													TEXT("lowerarm"), TEXT("hand") };
				static const TCHAR* LegNames[4] = { TEXT("thigh"), TEXT("calf"),
													TEXT("foot"),  TEXT("ball") };

				auto EmitLimb = [&Emitter](const TCHAR* const* Names, const TArray<FTransform>& Xf,
					const TCHAR* Side, int32 ParentIdx, const FTransform& ParentWTM)
				{
					int32      Idx = ParentIdx;
					FTransform WTM = ParentWTM;
					for (int32 i = 0; i < 4; ++i)
					{
						const FString Name = FString::Printf(TEXT("%s_%s"), Names[i], Side);
						Idx = Emitter.Emit(Name, Xf[i], &WTM, Idx);
						WTM = Xf[i];
					}
				};

				EmitLimb(ArmNames, ArmL, TEXT("l"), ChestIdx,  ChestWTM);
				EmitLimb(ArmNames, ArmR, TEXT("r"), ChestIdx,  ChestWTM);
				EmitLimb(LegNames, LegL, TEXT("l"), PelvisIdx, PelvisWTM);
				EmitLimb(LegNames, LegR, TEXT("r"), PelvisIdx, PelvisWTM);

				NumEmitted = Emitter.Num();
			} // FReferenceSkeletonModifier destructor commits RebuildRefSkeleton here.

			Diag.Infof(FString::Printf(
				TEXT("named %d bones (standard biped set); torso %d->6 and %d->4 joints, ")
				TEXT("arms %d/%d and legs %d/%d ->4, symmetrize=%s%s"),
				NumEmitted, LowerTorso.Num(), UpperTorso.Num(),
				Anatomy.ArmChainLeft.Num(), Anatomy.ArmChainRight.Num(),
				Anatomy.LegChainLeft.Num(), Anatomy.LegChainRight.Num(),
				Params.bSymmetrize ? TEXT("on") : TEXT("off"),
				Params.bFlipLeftRight ? TEXT(", left/right flipped") : TEXT("")));

			return true;
		}

		// ----------------------- Radial limb -----------------------
		static TArray<int32> CollectChain(
			int32 StartBone, const TArray<TArray<int32>>& Children)
		{
			TArray<int32> Chain;
			int32 Current = StartBone;
			while (true)
			{
				Chain.Add(Current);
				if (Children[Current].Num() != 1)
				{
					break;
				}
				Current = Children[Current][0];
			}
			return Chain;
		}

		static void FindLimbs(
			int32 Node, const TArray<TArray<int32>>& Children,
			TArray<TArray<int32>>& OutLimbChains, TArray<int32>& OutBodyBones)
		{
			const TArray<int32>& Kids = Children[Node];

			if (Kids.Num() == 0)
			{
				return;
			}
			if (Kids.Num() == 1)
			{
				OutBodyBones.Add(Node);
				FindLimbs(Kids[0], Children, OutLimbChains, OutBodyBones);
				return;
			}

			OutBodyBones.Add(Node);
			for (const int32 Child : Kids)
			{
				TArray<int32> Chain = CollectChain(Child, Children);
				OutLimbChains.Add(Chain);
				FindLimbs(Chain.Last(), Children, OutLimbChains, OutBodyBones);
			}
		}

		// Returns true when a bone was actually removed, so callers can stop looping once the
		// chain cannot shrink any further.
		static bool TrimOneFromChain(
			TArray<int32>& Chain, const TArray<FTransform>& CompSpace, TArray<bool>& OutTrimmedFlags)
		{
			if (Chain.Num() < 3)
			{
				return false;
			}

			float MinAngle = TNumericLimits<float>::Max();
			int32 MinPos   = INDEX_NONE;

			for (int32 Pos = 1; Pos < Chain.Num() - 1; ++Pos)
			{
				const FVector A = CompSpace[Chain[Pos - 1]].GetLocation();
				const FVector B = CompSpace[Chain[Pos    ]].GetLocation();
				const FVector C = CompSpace[Chain[Pos + 1]].GetLocation();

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

			if (MinPos != INDEX_NONE)
			{
				OutTrimmedFlags[Chain[MinPos]] = true;
				Chain.RemoveAt(MinPos);
				return true;
			}

			return false;
		}

		static TArray<FTransform> ResampleChain(
			const TArray<int32>& Chain, const TArray<FTransform>& CompSpace, int32 NumJoints)
		{
			TArray<FTransform> Result;
			if (Chain.IsEmpty() || NumJoints <= 0)
			{
				return Result;
			}
			if (NumJoints == 1)
			{
				Result.Add(CompSpace[Chain[0]]);
				return Result;
			}

			// Build arc-length table.
			TArray<float> ArcLen;
			ArcLen.Reserve(Chain.Num());
			ArcLen.Add(0.f);
			for (int32 i = 1; i < Chain.Num(); ++i)
			{
				float Seg = FVector::Dist(
					CompSpace[Chain[i - 1]].GetLocation(),
					CompSpace[Chain[i    ]].GetLocation());
				ArcLen.Add(ArcLen.Last() + Seg);
			}
			const float TotalLen = ArcLen.Last();

			// Degenerate: single bone or zero-length chain - stack all joints at the same position.
			if (Chain.Num() < 2 || TotalLen < UE_SMALL_NUMBER)
			{
				for (int32 j = 0; j < NumJoints; ++j)
				{
					Result.Add(CompSpace[Chain[0]]);
				}
				return Result;
			}

			Result.Reserve(NumJoints);

			for (int32 j = 0; j < NumJoints; ++j)
			{
				// Pin the ends exactly to avoid floating-point drift.
				if (j == 0)
				{
					Result.Add(CompSpace[Chain[0]]);
					continue;
				}
				if (j == NumJoints - 1)
				{
					Result.Add(CompSpace[Chain.Last()]);
					continue;
				}

				const float TargetDist = static_cast<float>(j) / static_cast<float>(NumJoints - 1) * TotalLen;

				// Find the segment that contains TargetDist.
				int32 SegIdx = Chain.Num() - 2; // fallback: last segment (always >= 0 here)
				for (int32 s = 0; s < Chain.Num() - 1; ++s)
				{
					if (ArcLen[s + 1] >= TargetDist)
					{
						SegIdx = s;
						break;
					}
				}

				const float SegLen = ArcLen[SegIdx + 1] - ArcLen[SegIdx];
				const float SegAlpha = (SegLen > UE_SMALL_NUMBER)
					? (TargetDist - ArcLen[SegIdx]) / SegLen
					: 0.f;

				const FVector PosA = CompSpace[Chain[SegIdx    ]].GetLocation();
				const FVector PosB = CompSpace[Chain[SegIdx + 1]].GetLocation();
				const FQuat   RotA = CompSpace[Chain[SegIdx    ]].GetRotation();
				const FQuat   RotB = CompSpace[Chain[SegIdx + 1]].GetRotation();

				Result.Add(FTransform(FQuat::Slerp(RotA, RotB, SegAlpha), FMath::Lerp(PosA, PosB, SegAlpha)));
			}

			return Result;
		}

		static FString AssignBodyName(float NormHeight, TMap<FString, int32>& NameCounter)
		{
			FString Base;
			if (NormHeight > 0.90f)
			{
				Base = TEXT("head");
			}
			else if (NormHeight > 0.78f)
			{
				Base = TEXT("neck_01");
			}
			else if (NormHeight > 0.68f)
			{
				Base = TEXT("spine_03");
			}
			else if (NormHeight > 0.58f)
			{
				Base = TEXT("spine_02");
			}
			else if (NormHeight > 0.46f)
			{
				Base = TEXT("spine_01");
			}
			else if (NormHeight > 0.10f)
			{
				Base = TEXT("pelvis");
			}
			else
			{
				Base = TEXT("root");
			}

			int32& Count = NameCounter.FindOrAdd(Base, 0);
			FString Result = (Count == 0) ? Base : FString::Printf(TEXT("%s_%d"), *Base, Count);
			++Count;
			return Result;
		}

		bool RunRadialLimbPlan(const FRadialLimbPlanParams& Params,
			const FDataflowSkeleton& InSkeleton, FDataflowSkeleton& OutSkeleton)
		{
			DataflowSkeletonNodes::BoneNaming::FSkeletonGraph Graph;
			if (!Graph.Build(InSkeleton, /*MinBones=*/1))
			{
				return false;
			}

			const TArray<FMeshBoneInfo>& RefBoneInfo = *Graph.BoneInfo;
			const TArray<TArray<int32>>& Children    = Graph.Children;
			const int32                  NumBones    = Graph.NumBones;

			// This plan appends synthetic "virtual" bones for evenly-spaced limb chains, so it
			// needs its own mutable copy rather than a view onto the graph.
			TArray<FTransform> CompSpace = Graph.CompSpace;

			// Step 1: Topology walk.
			TArray<TArray<int32>> LimbChains;
			TArray<int32>         BodyBones;
			FindLimbs(0, Children, LimbChains, BodyBones);

			// bTrimmed tracks bones excluded from the output skeleton.
			TArray<bool> bTrimmed;
			bTrimmed.Init(false, NumBones);

			// Step 2a: Trim body/spine to Params.MaxBodyJoints by removing the most-collinear
			// interior bone each pass. BodyBones from FindLimbs is root-first, so it forms
			// a valid ordered chain for TrimOneFromChain.
			if (Params.MaxBodyJoints > 0 && BodyBones.Num() > Params.MaxBodyJoints)
			{
				// we can only remove interior bones, so a two bone chain never shrinks,
				// make sure we stop as soon as a pass removes nothing instead of spinning
				while (BodyBones.Num() > Params.MaxBodyJoints
					&& TrimOneFromChain(BodyBones, CompSpace, bTrimmed))
				{
				}
			}

			// Step 2b: Prepare limb chains - either resample (evenly spaced) or trim.
			// For evenly-spaced mode: parallel chain data (body parent and virtual->parent map).
			TArray<int32>      SampledChainBodyParent;
			TMap<int32, int32> VirtualBoneParent;

			const bool bUsingSampledChains = Params.bEvenlySpaceJoints && Params.MaxJointsPerChain > 0;

			if (bUsingSampledChains)
			{
				SampledChainBodyParent.Reserve(LimbChains.Num());

				for (int32 ci = 0; ci < LimbChains.Num(); ++ci)
				{
					const TArray<int32>& OrigChain = LimbChains[ci];

					SampledChainBodyParent.Add(RefBoneInfo[OrigChain[0]].ParentIndex);

					for (const int32 b : OrigChain)
					{
						bTrimmed[b] = true;
					}

					TArray<FTransform> Sampled = ResampleChain(OrigChain, CompSpace, Params.MaxJointsPerChain);

					const int32 BaseIdx = CompSpace.Num();
					TArray<int32> VChain;
					VChain.Reserve(Sampled.Num());
					for (int32 j = 0; j < Sampled.Num(); ++j)
					{
						int32 VIdx = BaseIdx + j;
						VChain.Add(VIdx);
						CompSpace.Add(Sampled[j]);

						int32 Parent = (j == 0) ? SampledChainBodyParent[ci] : VChain[j - 1];
						VirtualBoneParent.Add(VIdx, Parent);
					}

					LimbChains[ci] = MoveTemp(VChain);
				}

				// If body bones were also trimmed, update virtual chain root parents to
				// skip over any now-trimmed body bone ancestors.
				for (int32 ci = 0; ci < LimbChains.Num(); ++ci)
				{
					int32 BodyParent = SampledChainBodyParent[ci];
					while (BodyParent != INDEX_NONE && bTrimmed[BodyParent])
					{
						BodyParent = RefBoneInfo[BodyParent].ParentIndex;
					}
					SampledChainBodyParent[ci] = BodyParent;
					if (!LimbChains[ci].IsEmpty())
					{
						VirtualBoneParent[LimbChains[ci][0]] = BodyParent;
					}
				}
			}
			else if (Params.MaxJointsPerChain > 0)
			{
				for (TArray<int32>& Chain : LimbChains)
				{
					// same as the body chain above, stop when a pass cannot remove anything
					while (Chain.Num() > Params.MaxJointsPerChain
						&& TrimOneFromChain(Chain, CompSpace, bTrimmed))
					{
					}
				}
			}

			// Step 3: Bounding box over non-trimmed original bones.
			FBox Bounds(ForceInit);
			for (int32 i = 0; i < NumBones; ++i)
			{
				if (!bTrimmed[i])
				{
					Bounds += CompSpace[i].GetLocation();
				}
			}

			const FVector Extent    = Bounds.GetSize();
			const float HeightRange = FMath::Max(Extent.Z, UE_SMALL_NUMBER);
			const float CenterX     = Bounds.GetCenter().X;

			// Step 3b: Effective parent - computed here so the reroot BFS and rebuild both
			// use the same walk-past-trimmed logic.
			TArray<int32> EffParent;
			EffParent.Init(INDEX_NONE, NumBones);
			for (int32 i = 0; i < NumBones; ++i)
			{
				int32 Ancestor = RefBoneInfo[i].ParentIndex;
				while (Ancestor != INDEX_NONE && bTrimmed[Ancestor])
				{
					Ancestor = RefBoneInfo[Ancestor].ParentIndex;
				}
				EffParent[i] = Ancestor;
			}

			// Step 4: Classify and sort limb chains.
			TArray<TArray<int32>*> LeftLimbs;
			TArray<TArray<int32>*> RightLimbs;
			for (TArray<int32>& Chain : LimbChains)
			{
				const float AttachX = CompSpace[Chain[0]].GetLocation().X;
				if (AttachX - CenterX < 0.f)
				{
					LeftLimbs.Add(&Chain);
				}
				else
				{
					RightLimbs.Add(&Chain);
				}
			}

			auto SortFrontToBack = [&CompSpace](TArray<TArray<int32>*>& Group)
			{
				Group.Sort([&CompSpace](const TArray<int32>& A, const TArray<int32>& B)
				{
					return CompSpace[A[0]].GetLocation().Y > CompSpace[B[0]].GetLocation().Y;
				});
			};
			SortFrontToBack(LeftLimbs);
			SortFrontToBack(RightLimbs);

			// Step 5: Assign names. Sized to cover original and virtual bones.
			TArray<FString> Names;
			Names.SetNum(CompSpace.Num());
			TMap<FString, int32> NameCounter;
			NameCounter.Reserve(64);

			const TArray<FString>& JointNames = Params.LimbJointNames.IsEmpty()
				? TArray<FString>{ TEXT("joint") }
				: Params.LimbJointNames;

			auto AssignLimbNames = [&JointNames, &NameCounter, &Names](TArray<TArray<int32>*>& Group, const FString& Side)
			{
				for (int32 LimbIdx = 0; LimbIdx < Group.Num(); ++LimbIdx)
				{
					const TArray<int32>& Chain = *Group[LimbIdx];
					const FString LimbPrefix   = Side + FString::FromInt(LimbIdx + 1) + TEXT("_");
					const int32   ChainLength  = Chain.Num();
					const bool    bAlpha       = (ChainLength > JointNames.Num());

					for (int32 Pos = 0; Pos < ChainLength; ++Pos)
					{
						FString JointLabel;
						if (bAlpha)
						{
							JointLabel = FString::Printf(TEXT("%c"), static_cast<TCHAR>(TEXT('a') + Pos));
						}
						else
						{
							const float ChainFraction = (ChainLength > 1)
								? static_cast<float>(Pos) / static_cast<float>(ChainLength - 1)
								: 0.5f;
							const int32 JointNameIndex =
								FMath::RoundToInt(ChainFraction * static_cast<float>(JointNames.Num() - 1));
							JointLabel = JointNames[JointNameIndex];
						}

						FString Base = LimbPrefix + JointLabel;
						int32& Count = NameCounter.FindOrAdd(Base, 0);
						Names[Chain[Pos]] = (Count == 0)
							? Base
							: FString::Printf(TEXT("%s_%d"), *Base, Count);
						++Count;
					}
				}
			};

			AssignLimbNames(LeftLimbs,  TEXT("l"));
			AssignLimbNames(RightLimbs, TEXT("r"));

			// Body bones: height-band, top-to-bottom. After Params.MaxBodyJoints trimming,
			// BodyBones only contains the surviving (non-trimmed) bones.
			BodyBones.Sort([&CompSpace](int32 A, int32 B)
			{
				return CompSpace[A].GetLocation().Z > CompSpace[B].GetLocation().Z;
			});
			for (const int32 Idx : BodyBones)
			{
				const float NormH = (CompSpace[Idx].GetLocation().Z - Bounds.Min.Z) / HeightRange;
				Names[Idx]        = AssignBodyName(NormH, NameCounter);
			}

			// Step 6: Rebuild skeleton.
			if (!Params.bRerootAtBodyHub)
			{
				// Index remapping: original non-trimmed bones first, then virtual bones.
				TArray<int32> NewIndex;
				NewIndex.Init(INDEX_NONE, CompSpace.Num());
				int32 NextIdx = 0;
				for (int32 i = 0; i < NumBones; ++i)
				{
					if (!bTrimmed[i])
					{
						NewIndex[i] = NextIdx++;
					}
				}
				for (int32 vi = NumBones; vi < CompSpace.Num(); ++vi)
				{
					NewIndex[vi] = NextIdx++;
				}

				FReferenceSkeletonModifier Modifier = OutSkeleton.ModifySkeleton();

				// Original non-trimmed bones.
				for (int32 i = 0; i < NumBones; ++i)
				{
					if (bTrimmed[i])
					{
						continue;
					}
					const int32 EP = EffParent[i];
					const FTransform NewLocal = (EP == INDEX_NONE)
						? CompSpace[i] : CompSpace[i].GetRelativeTransform(CompSpace[EP]);
					FMeshBoneInfo BoneInfo  = RefBoneInfo[i];
					BoneInfo.Name           = FName(*Names[i]);
					BoneInfo.ParentIndex    = (EP == INDEX_NONE) ? INDEX_NONE : NewIndex[EP];
					Modifier.Add(BoneInfo, NewLocal);
				}

				// Virtual limb bones (evenly-spaced mode). Body bones are already output
				// above, so virtual chain root parents (body bones) are always prior entries.
				if (bUsingSampledChains)
				{
					for (const TArray<int32>& VChain : LimbChains)
					{
						for (int32 j = 0; j < VChain.Num(); ++j)
						{
							const int32 VIdx      = VChain[j];
							const int32 ParentIdx = VirtualBoneParent[VIdx];

							const FTransform NewLocal = (ParentIdx == INDEX_NONE)
								? CompSpace[VIdx]
								: CompSpace[VIdx].GetRelativeTransform(CompSpace[ParentIdx]);

							FMeshBoneInfo BoneInfo;
							BoneInfo.Name        = FName(*Names[VIdx]);
							BoneInfo.ParentIndex = (ParentIdx == INDEX_NONE)
								? INDEX_NONE : NewIndex[ParentIdx];
							Modifier.Add(BoneInfo, NewLocal);
						}
					}
				}
			}
			else
			{
				// Re-root at body hub (centroid of limb attachment points).
				// BodyBones contains only non-trimmed body bones at this point.
				TSet<int32> BodyBoneSet(BodyBones);

				FVector LimbCentroid = FVector::ZeroVector;
				for (const TArray<int32>& Chain : LimbChains)
				{
					LimbCentroid += CompSpace[Chain[0]].GetLocation();
				}
				if (!LimbChains.IsEmpty())
				{
					LimbCentroid /= static_cast<float>(LimbChains.Num());
				}

				int32 BodyRootBone = BodyBones.IsEmpty() ? 0 : BodyBones[0];
				{
					float MinDistSq = FVector::DistSquared(
						CompSpace[BodyRootBone].GetLocation(), LimbCentroid);
					for (const int32 B : BodyBones)
					{
						const float DistSq = FVector::DistSquared(
							CompSpace[B].GetLocation(), LimbCentroid);
						if (DistSq < MinDistSq)
						{
							MinDistSq = DistSq;
							BodyRootBone = B;
						}
					}
				}

				// Build EffParent-based adjacency for body bones. This correctly handles
				// trimmed body bones between surviving ones (which would break an original
				// parent-child traversal). Two surviving body bones are adjacent if one's
				// EffParent is the other.
				TMap<int32, TArray<int32>> EffBodyChildren;
				for (const int32 B : BodyBones)
				{
					const int32 EP = EffParent[B];
					if (EP != INDEX_NONE && BodyBoneSet.Contains(EP))
					{
						EffBodyChildren.FindOrAdd(EP).Add(B);
					}
				}

				// BFS through surviving body bones using EffParent-based adjacency.
				TMap<int32, int32> NewBodyParent;
				for (const int32 B : BodyBones)
				{
					NewBodyParent.Add(B, INDEX_NONE);
				}
				{
					TArray<int32> BfsQ = { BodyRootBone };
					TSet<int32>   Seen = { BodyRootBone };
					for (int32 qi = 0; qi < BfsQ.Num(); ++qi)
					{
						const int32 Cur = BfsQ[qi];
						auto TryAdd = [&BodyBoneSet, &Seen, &NewBodyParent, &Cur, &BfsQ](int32 Nb)
						{
							if (Nb != INDEX_NONE && BodyBoneSet.Contains(Nb) && !Seen.Contains(Nb))
							{
								NewBodyParent[Nb] = Cur;
								Seen.Add(Nb);
								BfsQ.Add(Nb);
							}
						};
						// Traverse in both directions through EffParent-based adjacency.
						TryAdd(EffParent[Cur]);
						if (TArray<int32>* Kids = EffBodyChildren.Find(Cur))
						{
							for (const int32 Ch : *Kids)
							{
								TryAdd(Ch);
							}
						}
					}
				}

				// Build the full children map (body + limbs).
				TMap<int32, TArray<int32>> NewChildrenMap;
				for (const int32 B : BodyBones)
				{
					const int32 P = NewBodyParent[B];
					if (P != INDEX_NONE)
					{
						NewChildrenMap.FindOrAdd(P).Add(B);
					}
				}

				if (bUsingSampledChains)
				{
					for (int32 ci = 0; ci < LimbChains.Num(); ++ci)
					{
						const TArray<int32>& VChain    = LimbChains[ci];
						const int32          BodyParent = SampledChainBodyParent[ci];
						if (BodyParent != INDEX_NONE)
						{
							NewChildrenMap.FindOrAdd(BodyParent).Add(VChain[0]);
						}
						for (int32 j = 1; j < VChain.Num(); ++j)
						{
							NewChildrenMap.FindOrAdd(VChain[j - 1]).Add(VChain[j]);
						}
					}
				}
				else
				{
					for (int32 i = 0; i < NumBones; ++i)
					{
						if (!bTrimmed[i] && !BodyBoneSet.Contains(i))
						{
							const int32 P = EffParent[i];
							if (P != INDEX_NONE)
							{
								NewChildrenMap.FindOrAdd(P).Add(i);
							}
						}
					}
				}

				// BFS from hub -> parent-before-child order.
				TArray<int32> SortedBones;
				SortedBones.Reserve(CompSpace.Num());
				{
					TArray<int32> BfsQ = { BodyRootBone };
					for (int32 qi = 0; qi < BfsQ.Num(); ++qi)
					{
						const int32 Cur = BfsQ[qi];
						SortedBones.Add(Cur);
						if (TArray<int32>* Kids = NewChildrenMap.Find(Cur))
						{
							BfsQ.Append(*Kids);
						}
					}
				}

				TArray<int32> NewIndex;
				NewIndex.Init(INDEX_NONE, CompSpace.Num());
				for (int32 si = 0; si < SortedBones.Num(); ++si)
				{
					NewIndex[SortedBones[si]] = si;
				}

				FReferenceSkeletonModifier Modifier = OutSkeleton.ModifySkeleton();
				for (const int32 Bone : SortedBones)
				{
					int32 NewParent;
					if (Bone >= NumBones)
					{
						NewParent = VirtualBoneParent[Bone];
					}
					else if (BodyBoneSet.Contains(Bone))
					{
						NewParent = NewBodyParent[Bone];
					}
					else
					{
						NewParent = EffParent[Bone];
					}

					const FTransform NewLocal = (NewParent == INDEX_NONE)
						? CompSpace[Bone]
						: CompSpace[Bone].GetRelativeTransform(CompSpace[NewParent]);

					FMeshBoneInfo BoneInfo = (Bone < NumBones)
						? RefBoneInfo[Bone]
						: FMeshBoneInfo();
					BoneInfo.Name        = FName(*Names[Bone]);
					BoneInfo.ParentIndex = (NewParent == INDEX_NONE)
						? INDEX_NONE : NewIndex[NewParent];
					Modifier.Add(BoneInfo, NewLocal);
				}
			}
			return true;
		}

		// ------------------- Segmented spine (centipede) -------------------

		/** One leg chain hanging off a numbered spine segment. */
		struct FLegInfo
		{
			int32         SpineIdx = INDEX_NONE;
			/** 1 = right (+X), 0 = left (-X). */
			int32         Side     = 0;
			TArray<int32> Bones;
		};

		bool RunSegmentedSpinePlan(const FSegmentedSpinePlanParams& Params,
			const FDataflowSkeleton& InSkeleton, FDataflowSkeleton& OutSkeleton)
		{
			DataflowSkeletonNodes::BoneNaming::FSkeletonGraph Graph;
			if (!Graph.Build(InSkeleton, /*MinBones=*/2))
			{
				return false;
			}

			const TArray<FMeshBoneInfo>& BoneInfo  = *Graph.BoneInfo;
			const TArray<FTransform>&    CompSpace = Graph.CompSpace;
			const TArray<TArray<int32>>& Adj       = Graph.Adj;
			const int32                  NumBones  = Graph.NumBones;

			// -- Step 1: Identify spine endpoints. Score each bone for "front-spine-likely"
			//     and "back-spine-likely" using a combined Y + Z metric:
			//        FrontScore = Ynorm + Znorm     (extreme +Y AND high Z)
			//        BackScore  = (1-Ynorm) + Znorm (extreme -Y AND high Z)
			//     This prevents a foot that extends further forward than the head from
			//     being picked as the front endpoint - feet are low Z, body is high Z.
			float MinY = CompSpace[0].GetLocation().Y;
			float MaxY = MinY;
			float MinZ = CompSpace[0].GetLocation().Z;
			float MaxZ = MinZ;
			for (int32 i = 1; i < NumBones; ++i)
			{
				const FVector P = CompSpace[i].GetLocation();
				MinY = FMath::Min(MinY, P.Y);
				MaxY = FMath::Max(MaxY, P.Y);
				MinZ = FMath::Min(MinZ, P.Z);
				MaxZ = FMath::Max(MaxZ, P.Z);
			}
			const float YRange = FMath::Max(MaxY - MinY, UE_KINDA_SMALL_NUMBER);
			const float ZRange = FMath::Max(MaxZ - MinZ, UE_KINDA_SMALL_NUMBER);

			int32 MaxYZBone = 0;
			int32 MinYZBone = 0;
			float MaxYZScore = -FLT_MAX;
			float MinYZScore = -FLT_MAX;
			for (int32 i = 0; i < NumBones; ++i)
			{
				const FVector P = CompSpace[i].GetLocation();
				const float YN = (P.Y - MinY) / YRange;
				const float ZN = (P.Z - MinZ) / ZRange;
				const float FrontS = YN + ZN;
				const float BackS  = (1.f - YN) + ZN;
				if (FrontS > MaxYZScore)
				{
					MaxYZScore = FrontS;
					MaxYZBone = i;
				}
				if (BackS  > MinYZScore)
				{
					MinYZScore = BackS;
					MinYZBone = i;
				}
			}
			const int32 FrontEnd = Params.bReverseSpineDirection ? MinYZBone : MaxYZBone;
			const int32 BackEnd  = Params.bReverseSpineDirection ? MaxYZBone : MinYZBone;

			// -- Step 2: BFS shortest path from FrontEnd to BackEnd -> spine chain (front->back order).
			TArray<int32> SpineBones;
			{
				TArray<int32> Pred;
				Pred.Init(INDEX_NONE, NumBones);
				TArray<bool> Vis;
				Vis.Init(false, NumBones);
				TArray<int32> Q;
				Q.Reserve(NumBones);
				Q.Add(FrontEnd);
				Vis[FrontEnd] = true;
				bool bFound = (FrontEnd == BackEnd);
				for (int32 qi = 0; qi < Q.Num() && !bFound; ++qi)
				{
					for (const int32 Nb : Adj[Q[qi]])
					{
						if (Vis[Nb])
						{
							continue;
						}
						Vis[Nb] = true;
						Pred[Nb] = Q[qi];
						Q.Add(Nb);
						if (Nb == BackEnd)
						{
							bFound = true;
							break;
						}
					}
				}
				if (bFound)
				{
					for (int32 C = BackEnd; C != INDEX_NONE; C = Pred[C])
					{
						SpineBones.Add(C);
						if (C == FrontEnd)
						{
							break;
						}
					}
					// Reverse so spine runs front -> back.
					Algo::Reverse(SpineBones);
				}
				else
				{
					SpineBones.Add(FrontEnd);
				}
			}
			const TSet<int32> SpineSet(SpineBones);

			// -- Step 3: For each spine bone, find leg branches and walk each outward.
			//     Walker stops at the first branch or leaf - branched limbs (e.g., toe
			//     splits) leave the side bones as orphans handled in Step 6.
			auto WalkLeg = [&Adj](int32 Start, int32 From) -> TArray<int32>
			{
				TArray<int32> Chain;
				int32 Cur = Start;
				int32 Prev = From;
				while (Cur != INDEX_NONE)
				{
					Chain.Add(Cur);
					int32 Next = INDEX_NONE;
					int32 Count = 0;
					for (const int32 Nb : Adj[Cur])
					{
						if (Nb != Prev)
						{
							Next = Nb;
							++Count;
						}
					}
					if (Count != 1)
					{
						break;
					}
					Prev = Cur;
					Cur = Next;
				}
				return Chain;
			};

			// Iteratively remove the most-collinear interior bone (smallest deflection
			// angle between incoming and outgoing segments) until the chain is short
			// enough. The first and last bones are always preserved. Removed bones are
			// recorded in DroppedBones so the orphan pass in Step 6 doesn't re-emit them.
			TSet<int32> DroppedBones;
			auto TrimChain = [&Graph, &DroppedBones](TArray<int32>& Chain, int32 MaxLen)
			{
				TArray<int32> Removed;
				DataflowSkeletonNodes::BoneNaming::TrimChainToLength(Graph, Chain, MaxLen, &Removed);
				for (const int32 R : Removed)
				{
					DroppedBones.Add(R);
				}
			};

			TArray<FLegInfo> Legs;
			Legs.Reserve(SpineBones.Num() * 2);
			for (int32 si = 0; si < SpineBones.Num(); ++si)
			{
				const int32 SpineB = SpineBones[si];
				for (const int32 Nb : Adj[SpineB])
				{
					if (SpineSet.Contains(Nb))
					{
						continue;
					}
					FLegInfo Leg;
					Leg.SpineIdx = si;
					Leg.Side     = (CompSpace[Nb].GetLocation().X >= 0.f) ? 1 : 0;
					Leg.Bones    = WalkLeg(Nb, SpineB);
					if (Params.MaxJointsPerChain > 0)
					{
						TrimChain(Leg.Bones, Params.MaxJointsPerChain);
					}
					Legs.Add(MoveTemp(Leg));
				}
			}

			// -- Step 4: Pair-numbering. Only spine segments that have at least one leg
			//     consume a pair index, so segments without legs don't waste numbers.
			TArray<int32> PairOnSpine;
			PairOnSpine.Init(0, SpineBones.Num());
			{
				int32 NextPair = 1;
				for (int32 si = 0; si < SpineBones.Num(); ++si)
				{
					bool bHasLeg = false;
					for (const FLegInfo& Leg : Legs)
					{
						if (Leg.SpineIdx == si)
						{
							bHasLeg = true;
							break;
						}
					}
					if (bHasLeg)
					{
						PairOnSpine[si] = NextPair++;
					}
				}
			}

			// -- Step 5: Emit output skeleton. Spine first, then legs, then orphans.
			// Scoped so FReferenceSkeletonModifier's destructor runs RebuildRefSkeleton BEFORE
			// the caller reads OutSkeleton; until that rebuild runs the skeleton reports 0 bones.
			{
				FReferenceSkeletonModifier Mod = OutSkeleton.ModifySkeleton();
				TArray<int32> OutIdxOf;
				OutIdxOf.Init(INDEX_NONE, NumBones);
				TArray<FTransform> WorldTMs;
				WorldTMs.Reserve(NumBones);
				TSet<FName> UsedNames;
				UsedNames.Reserve(NumBones);

				auto EmitBone = [&UsedNames, &WorldTMs, &CompSpace, &Mod, &OutIdxOf](
					int32 InputIdx, const FString& BaseName, int32 ParentOutIdx) -> int32
				{
					// Uniquify the name against everything already emitted - FReferenceSkeleton
					// asserts on duplicates. Collisions happen when a spine bone has multiple
					// legs on the same side, or when an orphan's original name collides with
					// a previously-emitted bone.
					FString FinalName = BaseName;
					FName   FinalFName = FName(*FinalName);
					if (UsedNames.Contains(FinalFName))
					{
						int32 Suffix = 2;
						do
						{
							FinalName  = FString::Printf(TEXT("%s_%d"), *BaseName, Suffix++);
							FinalFName = FName(*FinalName);
						} while (UsedNames.Contains(FinalFName));
					}

					const FTransform ParentWTM = (ParentOutIdx == INDEX_NONE)
						? FTransform::Identity : WorldTMs[ParentOutIdx];
					const FTransform Local = CompSpace[InputIdx].GetRelativeTransform(ParentWTM);

					FMeshBoneInfo NewInfo;
					NewInfo.Name        = FinalFName;
					NewInfo.ExportName  = FinalName;
					NewInfo.ParentIndex = ParentOutIdx;
					Mod.Add(NewInfo, Local);

					const int32 NewIdx = WorldTMs.Num();
					WorldTMs.Add(CompSpace[InputIdx]);
					OutIdxOf[InputIdx] = NewIdx;
					UsedNames.Add(FinalFName);
					return NewIdx;
				};

				// Spine chain.
				int32 PrevSpineOut = INDEX_NONE;
				for (int32 si = 0; si < SpineBones.Num(); ++si)
				{
					const FString BoneName = FString::Printf(TEXT("spine_%02d"), si + 1);
					PrevSpineOut = EmitBone(SpineBones[si], BoneName, PrevSpineOut);
				}

				// Leg chains.
				for (const FLegInfo& Leg : Legs)
				{
					const int32 PairNum = PairOnSpine[Leg.SpineIdx];
					const TCHAR* SideToken = (Leg.Side == 1) ? TEXT("r") : TEXT("l");
					int32 PrevLegOut = OutIdxOf[SpineBones[Leg.SpineIdx]];
					for (int32 j = 0; j < Leg.Bones.Num(); ++j)
					{
						const FString BoneName = FString::Printf(TEXT("%s_leg_%02d_%02d"),
							SideToken, PairNum, j + 1);
						PrevLegOut = EmitBone(Leg.Bones[j], BoneName, PrevLegOut);
					}
				}

				// -- Step 6: Orphans - bones not on the spine or any leg. Iterate until
				//     stable so an orphan whose neighbor is also an orphan gets a chance
				//     to land after the neighbor is processed in a later pass.
				bool bProgress = true;
				while (bProgress)
				{
					bProgress = false;
					for (int32 i = 0; i < NumBones; ++i)
					{
						if (OutIdxOf[i] != INDEX_NONE)
						{
							continue;
						}
						if (DroppedBones.Contains(i)) // intentionally trimmed out
						{
							continue;
						}

						// Prefer an emitted neighbor in the original parent-child adjacency
						// (it's the natural parent). Fall back to the nearest emitted bone
						// anywhere in the skeleton by 3D distance.
						int32 ParentOutIdx = INDEX_NONE;
						for (const int32 Nb : Adj[i])
						{
							if (OutIdxOf[Nb] != INDEX_NONE)
							{
								ParentOutIdx = OutIdxOf[Nb];
								break;
							}
						}
						if (ParentOutIdx == INDEX_NONE)
						{
							// No emitted neighbor yet - try later.
							continue;
						}

						EmitBone(i, BoneInfo[i].Name.ToString(), ParentOutIdx);
						bProgress = true;
					}
				}

				// Any bone still unprocessed (its entire component disconnected from spine,
				// and not a trim-dropped bone) gets attached to spine_01 as a fallback so
				// nothing is silently dropped that we didn't deliberately drop.
				const int32 RootOut = SpineBones.Num() > 0 ? OutIdxOf[SpineBones[0]] : INDEX_NONE;
				for (int32 i = 0; i < NumBones; ++i)
				{
					if (OutIdxOf[i] != INDEX_NONE)
					{
						continue;
					}
					if (DroppedBones.Contains(i))
					{
						continue;
					}
					EmitBone(i, BoneInfo[i].Name.ToString(), RootOut);
				}
			} // FReferenceSkeletonModifier destructor commits RebuildRefSkeleton here.
			return true;
		}

		// ------------------- Segmented body (millipede) -------------------

		bool RunSegmentedBodyPlan(const FSegmentedBodyPlanParams& Params,
			const FDataflowSkeleton& InSkeleton, FDataflowSkeleton& OutSkeleton)
		{
			DataflowSkeletonNodes::BoneNaming::FSkeletonGraph Graph;
			if (!Graph.Build(InSkeleton, /*MinBones=*/2))
			{
				return false;
			}

			const TArray<FMeshBoneInfo>& RefBoneInfo  = *Graph.BoneInfo;
			const TArray<FTransform>&    CompSpace    = Graph.CompSpace;
			const TArray<FVector>&       Pos          = Graph.Pos;
			const TArray<TArray<int32>>& BoneChildren = Graph.Children;
			const TArray<TArray<int32>>& Adj          = Graph.Adj;
			const int32                  NumBones     = Graph.NumBones;

			// Branches off the body are walked with the shared conservative single-child walk,
			// the same one the other plans use for this purpose.
			auto WalkBranchChain = [&Graph](int32 Start, int32 From) -> TArray<int32>
			{
				return DataflowSkeletonNodes::BoneNaming::WalkChain(Graph, Start, From);
			};

			// -- Step 1: Detect body bones (degree >= 3 = body neighbors + leg roots) -
			TSet<int32> BodySet;
			for (int32 i = 0; i < NumBones; ++i)
			{
				if (Adj[i].Num() >= 3)
				{
					BodySet.Add(i);
				}
			}

			if (BodySet.IsEmpty())
			{
				return false;
			}

			// -- Step 2: Walk the body chain (linear path through body bones) ---------
			// Find an endpoint: a body bone with at most 1 body-bone neighbor.
			int32 BodyStart = INDEX_NONE;
			for (const int32 B : BodySet)
			{
				int32 BodyNbCount = 0;
				for (const int32 Nb : Adj[B])
				{
					if (BodySet.Contains(Nb))
					{
						++BodyNbCount;
					}
				}
				if (BodyNbCount <= 1)
				{
					BodyStart = B;
					break;
				}
			}
			if (BodyStart == INDEX_NONE)
			{
				BodyStart = *BodySet.CreateConstIterator();
			}

			TArray<int32> BodyChain;
			{
				int32 Cur = BodyStart;
				int32 Prev = INDEX_NONE;
				while (Cur != INDEX_NONE)
				{
					BodyChain.Add(Cur);
					int32 Next = INDEX_NONE;
					for (const int32 Nb : Adj[Cur])
					{
						if (BodySet.Contains(Nb) && Nb != Prev)
						{
							Next = Nb;
							break;
						}
					}
					Prev = Cur;
					Cur = Next;
				}
			}

			// -- Step 3: Orient head-to-tail (shallower end = head) -------------------
			auto GetDepth = [&RefBoneInfo](int32 B) -> int32
			{
				int32 Depth = 0;
				for (int32 C = B; C != INDEX_NONE; C = RefBoneInfo[C].ParentIndex)
				{
					++Depth;
				}
				return Depth;
			};
			{
				const bool bEnd0Shallower = GetDepth(BodyChain[0]) <= GetDepth(BodyChain.Last());
				const bool bEnd0IsHead    = Params.bFlipBodyAxis ? !bEnd0Shallower : bEnd0Shallower;
				if (!bEnd0IsHead)
				{
					Algo::Reverse(BodyChain);
				}
			}

			// -- Step 4: Spine and lateral directions ---------------------------------
			const FVector SpineDir   = (Pos[BodyChain.Last()] - Pos[BodyChain[0]]).GetSafeNormal();
			const FVector LateralVec = FVector::CrossProduct(FVector::UpVector, SpineDir).GetSafeNormal();

			// -- Step 5: Build output skeleton ----------------------------------------
			int32 NumAdded = 0;
			TSet<FName> EmittedNames;
			FReferenceSkeletonModifier Mod = OutSkeleton.ModifySkeleton();

			auto Emit = [&Mod, &NumAdded, &EmittedNames](const FString& BoneName, const FTransform& WTM,
							const FTransform* ParentWTM, int32 ParentIdx) -> int32
			{
				FMeshBoneInfo Info;
				// A one node body with several branches asks for 'head' more than once, and
				// Mod.Add asserts on a duplicate, so make the name unique first.
				Info.Name        = DataflowSkeletonNodes::MakeUniqueBoneName(EmittedNames, FName(*BoneName));
				Info.ExportName  = Info.Name.ToString();
				Info.ParentIndex = ParentIdx;
				Mod.Add(Info, ParentWTM ? WTM.GetRelativeTransform(*ParentWTM) : WTM);
				return NumAdded++;
			};

			TFunction<void(int32, int32, const FTransform&)> EmitSubtree;
			EmitSubtree = [&BoneChildren, &Emit, &RefBoneInfo, &CompSpace, &EmitSubtree](
				int32 BoneIdx, int32 ParentOutIdx, const FTransform& ParentWTM)
			{
				for (const int32 Child : BoneChildren[BoneIdx])
				{
					const int32 NewIdx = Emit(RefBoneInfo[Child].Name.ToString(),
											  CompSpace[Child], &ParentWTM, ParentOutIdx);
					EmitSubtree(Child, NewIdx, CompSpace[Child]);
				}
			};

			// Emit body chain: body_01 (head end) -> body_N (tail end)
			TArray<int32> BodyOutIdx;
			BodyOutIdx.SetNum(BodyChain.Num());
			for (int32 i = 0; i < BodyChain.Num(); ++i)
			{
				const FTransform& WTM   = CompSpace[BodyChain[i]];
				const FTransform* ParWT = (i == 0) ? nullptr : &CompSpace[BodyChain[i - 1]];
				const int32       ParIdx = (i == 0) ? INDEX_NONE : BodyOutIdx[i - 1];
				BodyOutIdx[i] = Emit(FString::Printf(TEXT("body_%02d"), i + 1), WTM, ParWT, ParIdx);
			}

			// -- Step 6: Per-segment legs and head/tail sub-trees ---------------------
			const int32 MaxJoints = FMath::Max(Params.NumLegJoints, 0);

			for (int32 i = 0; i < BodyChain.Num(); ++i)
			{
				const int32       B     = BodyChain[i];
				const int32       BOut  = BodyOutIdx[i];
				const FTransform& BWTM  = CompSpace[B];
				const FVector&    BPos  = Pos[B];

				struct FBranchData
				{
					int32         Root;
					float         LateralDot;  // positive = left, negative = right
					TArray<int32> Chain;
				};
				TArray<FBranchData> Legs;
				TArray<FBranchData> SubTrees;

				for (const int32 Nb : Adj[B])
				{
					if (BodySet.Contains(Nb))
					{
						continue;
					}

					TArray<int32> Chain = WalkBranchChain(Nb, B);

					// Classify by the maximum lateral fraction seen along the chain.
					float MaxFrac   = 0.f;
					float LatAtMax  = 0.f;
					for (const int32 Ci : Chain)
					{
						const FVector Offset = Pos[Ci] - BPos;
						const float   Dist   = Offset.Size();
						if (Dist < UE_KINDA_SMALL_NUMBER)
						{
							continue;
						}
						const float   LateralDist = FMath::Abs(FVector::DotProduct(Offset, LateralVec));
						const float   LateralFrac = LateralDist / Dist;
						if (LateralFrac > MaxFrac)
						{
							MaxFrac  = LateralFrac;
							LatAtMax = FVector::DotProduct(Offset, LateralVec);
						}
					}

					if (MaxFrac >= Params.LateralThreshold)
					{
						FBranchData BD;
						BD.Root       = Nb;
						BD.LateralDot = LatAtMax;
						BD.Chain      = MoveTemp(Chain);
						Legs.Add(MoveTemp(BD));
					}
					else
					{
						FBranchData BD;
						BD.Root       = Nb;
						BD.LateralDot = LatAtMax;
						BD.Chain      = MoveTemp(Chain);
						SubTrees.Add(MoveTemp(BD));
					}
				}

				// Left legs first (positive lateral), then right legs.
				Legs.Sort([](const FBranchData& A, const FBranchData& B)
				{
					return A.LateralDot > B.LateralDot;
				});

				// Emit leg chains.
				for (const FBranchData& LD : Legs)
				{
					const FString Side      = (LD.LateralDot >= 0.f) ? TEXT("l") : TEXT("r");
					const int32   EmitCount = (MaxJoints > 0) ? FMath::Min(LD.Chain.Num(), MaxJoints) : LD.Chain.Num();

					int32      CurIdx = BOut;
					FTransform CurWTM = BWTM;
					for (int32 k = 0; k < EmitCount; ++k)
					{
						const FTransform& WTM = CompSpace[LD.Chain[k]];
						// First joint: l_leg_01 / r_leg_01; subsequent: l_leg_01_2, l_leg_01_3, ...
						const FString BName = (k == 0)
							? FString::Printf(TEXT("%s_leg_%02d"),      *Side, i + 1)
							: FString::Printf(TEXT("%s_leg_%02d_%d"),   *Side, i + 1, k + 1);
						CurIdx = Emit(BName, WTM, &CurWTM, CurIdx);
						CurWTM = WTM;
					}
					// Preserve any branches off the tip when we haven't trimmed.
					if (MaxJoints == 0 || LD.Chain.Num() <= MaxJoints)
					{
						EmitSubtree(LD.Chain.Last(), CurIdx, CurWTM);
					}
				}

				// Emit non-leg sub-trees.
				for (const FBranchData& SD : SubTrees)
				{
					if (i == 0)
					{
						// Head end: root bone renamed "head", children keep original names.
						const int32 HeadIdx = Emit(TEXT("head"), CompSpace[SD.Root], &BWTM, BOut);
						EmitSubtree(SD.Root, HeadIdx, CompSpace[SD.Root]);
					}
					else
					{
						// Tail end or unexpected mid-body branch: preserve original names.
						const int32 NewIdx = Emit(RefBoneInfo[SD.Root].Name.ToString(),
												  CompSpace[SD.Root], &BWTM, BOut);
						EmitSubtree(SD.Root, NewIdx, CompSpace[SD.Root]);
					}
				}
			}
			return true;
		}
	}
}
