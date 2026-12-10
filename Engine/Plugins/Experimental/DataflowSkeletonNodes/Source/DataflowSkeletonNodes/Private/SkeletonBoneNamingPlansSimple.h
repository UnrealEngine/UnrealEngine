// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

struct FDataflowSkeleton;
class USkeleton;

// FPlanDiagnostics is shared with the hubbed plan.
#include "SkeletonBoneNamingPlanHubbed.h"

/**
 * The four bone-naming plans that are not hub-and-branch.
 *
 * Unlike the hubbed plan (see SkeletonBoneNamingPlanHubbed.h) these four do not
 * share an emission strategy with each other - a biped names every input bone in place, a radial
 * limb rebuilds the hierarchy, and the two segmented plans number a body chain. They share only
 * the traversal primitives in SkeletonBoneNamingCore.h, so each keeps its own function.
 *
 * Every Run*Plan returns false without emitting when the input skeleton is too small for the
 * plan to say anything.
 */
namespace DataflowSkeletonNodes
{
	namespace BoneNaming
	{
		/**
		 * Conforms a medial-derived skeleton to a template biped rig.
		 *
		 * TemplateSkeleton supplies the bone set, hierarchy and names; the plan detects the
		 * creature's anatomy structurally and fills each template slot from the matching detected
		 * chain, resampling to whatever joint count the template declares. Nothing is matched by
		 * name - the mapping is structural, which is what makes it work across naming conventions.
		 */
		struct FBipedPlanParams
		{
			/** Required. The rig to conform to, e.g. /Game/Characters/Mannequins/Meshes/SK_Mannequin. */
			const USkeleton* TemplateSkeleton = nullptr;

			/**
			 * Mirror each limb pair against itself after resampling, so left and right are exact
			 * counterparts. On by default: parity with the template is part of the point.
			 */
			bool bSymmetrize = true;

			/** See FHubbedPlanParams: |lateral| / body length below which a branch is midline. */
			float MidlineLateralFraction = 0.05f;

			/** Off-chain subtrees this size or smaller are discounted when finding the hubs. */
			int32 SpikeMaxBoneCount = 2;

			/**
			 * Per-joint vertical nudges in WORLD UNITS, applied after the joint is placed. 0 means
			 * exactly where the conform put it.
			 *
			 * Deliberate escape hatches, not corrections. The shoulder pair in particular has no
			 * counterpart in a medial skeleton - the arm chain starts around the armpit, below the
			 * real joint - so clavicle and upperarm come from the template's proportions and there
			 * is nothing in the input to measure them against. Every template-relative basis
			 * (scaled straight-line offset, torso Z-fraction, torso arc-fraction) lands within half
			 * a unit of the same answer, so a character whose shoulders sit differently has to be
			 * dialed in rather than inferred.
			 *
			 * Each applies to one slot of the limb chain, by the ChainIndex that ResolveTemplateSlots
			 * assigns from the bone's name - so these are exact, not positional guesses. The hand
			 * and ball have none: they come from the detected chain tip and measure accurate.
			 */
			float ShoulderHeightAdjust = 0.f;	// clavicle + upperarm
			float ElbowHeightAdjust    = 0.f;	// lowerarm
			float HipHeightAdjust      = 0.f;	// thigh
			float KneeHeightAdjust     = 0.f;	// calf
			float AnkleHeightAdjust    = 0.f;	// foot
		};

		bool RunBipedPlan(const FBipedPlanParams& Params, const FDataflowSkeleton& InSkeleton,
			FDataflowSkeleton& OutSkeleton, const FPlanDiagnostics& Diag = FPlanDiagnostics());

		/**
		 * Names a biped as the standard 26-bone set, with no template involved.
		 *
		 *   root, pelvis, spine_01..05, neck_01..02, head,
		 *   clavicle/upperarm/lowerarm/hand and thigh/calf/foot/ball per side
		 *
		 * ALWAYS exactly 26: every chain is resampled to a fixed joint count, so a sparse input
		 * gets interpolated joints and a dense one gets decimated. Downstream can rely on the set.
		 *
		 * Shares its anatomy detection with RunBipedPlan, so fixes to limb finding benefit both.
		 * Unlike the hubbed and segmented plans it emits UE Mannequin names - side as a SUFFIX,
		 * clavicle_l rather than l_clavicle - so the result drops straight onto Mannequin
		 * animations and through the SkinMeshToSkeleton / ScalePhysicsAssetToSkeleton chain.
		 */
		struct FBipedNamingPlanParams
		{
			/** Mirror each limb pair about the body's own midline so left and right match exactly. */
			bool bSymmetrize = true;

			/** Off-chain subtrees this size or smaller are discounted when walking limbs. */
			int32 SpikeMaxBoneCount = 2;

			/**
			 * Swap which side is named _l.
			 *
			 * The feet fix the lateral axis but not its sign, and with no template to compare
			 * against the convention is SK_Mannequin's: left is +X. A character authored facing
			 * the other way needs this, and getting it wrong mirrors the entire rig.
			 */
			bool bFlipLeftRight = false;
		};

		bool RunBipedNamingPlan(const FBipedNamingPlanParams& Params,
			const FDataflowSkeleton& InSkeleton, FDataflowSkeleton& OutSkeleton,
			const FPlanDiagnostics& Diag = FPlanDiagnostics());

		/** Topology-driven numbered limbs for spiders, crabs and tentacled bodies. */
		struct FRadialLimbPlanParams
		{
			float           LateralThreshold  = 0.25f;
			int32           MaxJointsPerChain = 0;
			bool            bEvenlySpaceJoints = false;
			int32           MaxBodyJoints     = 0;
			bool            bRerootAtBodyHub  = false;
			TArray<FString> LimbJointNames;
		};

		bool RunRadialLimbPlan(const FRadialLimbPlanParams& Params,
			const FDataflowSkeleton& InSkeleton, FDataflowSkeleton& OutSkeleton);

		/** Centipede-style: spine_NN along the body with l_/r_leg_KK_SS pairs. */
		struct FSegmentedSpinePlanParams
		{
			bool  bReverseSpineDirection = true;
			int32 MaxJointsPerChain      = 0;
		};

		bool RunSegmentedSpinePlan(const FSegmentedSpinePlanParams& Params,
			const FDataflowSkeleton& InSkeleton, FDataflowSkeleton& OutSkeleton);

		/** Millipede/caterpillar: body_NN detected by graph degree, with per-segment leg pairs. */
		struct FSegmentedBodyPlanParams
		{
			int32 NumLegJoints     = 5;
			float LateralThreshold = 0.3f;
			bool  bFlipBodyAxis    = false;
		};

		bool RunSegmentedBodyPlan(const FSegmentedBodyPlanParams& Params,
			const FDataflowSkeleton& InSkeleton, FDataflowSkeleton& OutSkeleton);
	}
}
