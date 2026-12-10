// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

struct FDataflowSkeleton;

namespace DataflowSkeletonNodes
{
	namespace BoneNaming
	{
		/**
		 * Optional diagnostic sinks. The Dataflow nodes wire these to Context.Info /
		 * Context.Warning so per-node messages still appear in the graph editor; leaving them
		 * unset silences the plan.
		 */
		struct FPlanDiagnostics
		{
			TFunction<void(const FString&)> Info;
			TFunction<void(const FString&)> Warn;

			void Infof(const FString& Message) const
			{
				if (Info)
				{
					Info(Message);
				}
			}

			void Warnf(const FString& Message) const
			{
				if (Warn)
				{
					Warn(Message);
				}
			}
		};

		/**
		 * Every knob the hub-and-branch plan understands. NumWings == 0 gives a plain
		 * quadruped; NumWings > 0 additionally classifies chest branches into wings.
		 */
		struct FHubbedPlanParams
		{
			// -- Naming ----------------------------------------------------------------
			TArray<FString> ForeLegJointNames;
			TArray<FString> HindLegJointNames;
			TArray<FString> WingJointNames;

			// -- Counts ----------------------------------------------------------------
			/**
			 * Optional override. 0 (default) derives the count from bilateral symmetry: limbs come
			 * in mirrored lateral pairs, so counting the pairs at each hub gives the answer without
			 * anyone typing it. > 0 caps the derived pairs to NumLegs / 2 per hub.
			 */
			int32 NumLegs           = 0;
			int32 NumLegJoints      = 5;
			/**
			 * Optional override, same convention as NumLegs. 0 derives the wing count by splitting
			 * the chest limb pairs at the largest tip-height gap.
			 */
			int32 NumWings          = 0;
			int32 WingFingerCount   = 3;
			/** 0 preserves input bone positions; > 0 synthesizes N evenly-spaced bones. */
			int32 SpineJointCount   = 0;
			int32 NeckJointCount    = 0;
			int32 TailJointCount    = 0;
			/** Synthesized toe fan, used only as a fallback when the input foot is bare. */
			int32 ToeCountPerFoot   = 0;
			/** Off-chain subtrees this size or smaller are spikes / horns. 0 = plain degree. */
			int32 SpikeMaxBoneCount = 2;

			// -- Classification --------------------------------------------------------

			/**
			 * Only read when bUseLegacyAngleClassification is set. The angle test it drives
			 * mis-classifies splayed forelegs as wings, which is why it is no longer the default.
			 */
			float WingAngleThreshold = 45.0f;
			bool  bFlipBodyAxis      = false;

			/**
			 * |lateral| / body length below which a branch counts as midline - a neck, tail or
			 * dorsal stub rather than a limb. Measured necks and tails sit at <= 0.026 while
			 * genuine limbs start around 0.065, so 0.05 separates them with margin.
			 */
			float MidlineLateralFraction = 0.05f;

			/**
			 * Minimum gap in tip height (as a fraction of the skeleton's Z span) between
			 * consecutive limb pairs before the upper group is called wings. Stops two leg pairs
			 * from being split into legs plus wings.
			 */
			float MinWingHeightGap = 0.15f;

			/**
			 * Restores the pre-symmetry classification: absolute angle from world-down for
			 * leg-vs-wing, and NumLegs / NumWings as required counts. Retained so the assets
			 * authored against that behavior stay bit-for-bit identical until migrated; intended
			 * to be removed once they are.
			 */
			bool bUseLegacyAngleClassification = false;

			// -- Placement -------------------------------------------------------------
			float ChestRaiseZ           = 0.0f;
			float ChestForwardOffset    = 0.0f;
			float ClavicleRaiseFraction = 0.75f;
			bool  bRaiseClavicles       = false;
			bool  bRaiseThighs          = false;
			/**
			 * Mirrors each left/right limb pair against itself: Z averaged, |Y| averaged with
			 * each side's sign preserved, X untouched. The deprecated QuadrupedBoneNaming node
			 * always enables this for both forelegs and hindlegs.
			 */
			bool  bSymmetrizeLegPairs   = false;

			/**
			 * Trims each leg chain to NumLegJoints. Bones past the cap are left unconsumed and
			 * reappear under their input names via EmitSubtree at the leg tip - desirable for a
			 * dragon (real toes and claws come through), but it leaks raw bone names for a
			 * plain quadruped; set false there to consume the whole walked chain.
			 */
			bool  bCapLegChains         = true;

			// -- Overrides -------------------------------------------------------------
			FString HeadBoneOverride;
			FString ChestBoneOverride;
			FString PelvisBoneOverride;
		};

		/**
		 * Classifies a medial skeleton into pelvis / spine / chest / forelegs / wings / neck /
		 * hindlegs / tail and writes a renamed skeleton to OutSkeleton.
		 *
		 * Returns false (emitting nothing) when the input has fewer than two bones, so callers
		 * can skip diagnostics for a degenerate evaluation.
		 */
		bool RunHubbedPlan(const FHubbedPlanParams& Params, const FDataflowSkeleton& InSkeleton,
			FDataflowSkeleton& OutSkeleton, const FPlanDiagnostics& Diag = FPlanDiagnostics());
	}
}
