// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"
#include "Animation/Skeleton.h"

#include "BoneNamingDataflowNode.generated.h"

/**
 * Which body plan the input skeleton is classified against.
 *
 * Values are explicit and must stay stable, because saved graphs store the number: only ever
 * append. 0 is unused; a graph holding an unknown value hits the switch's default case, which
 * reports it.
 */
UENUM()
enum class EBoneNamingBodyPlan : uint8
{
	/**
	 * Pelvis and chest hubs with spine, neck, tail and legs. Set NumWings > 0 to also classify
	 * chest branches into wings - that is the winged / dragon case, same code path.
	 */
	Quadruped      = 1 UMETA(DisplayName = "Quadruped / Winged"),

	/** Any sub-tree branching off the trunk becomes a numbered limb (spiders, crabs, tentacles). */
	RadialLimb     = 2 UMETA(DisplayName = "Radial Limb"),

	/** Linear body along Y named spine_NN, with l_/r_leg_KK_SS pairs (centipede). */
	SegmentedSpine = 3 UMETA(DisplayName = "Segmented Spine"),

	/** Body bones detected by graph degree, named body_NN with per-segment leg pairs. */
	SegmentedBody  = 4 UMETA(DisplayName = "Segmented Body"),

	/**
	 * Standard 26-bone humanoid: root, pelvis, spine_01..05, neck_01..02, head, and
	 * clavicle/upperarm/lowerarm/hand plus thigh/calf/foot/ball per side. Always exactly 26,
	 * whatever the input's joint count. Unlike the other plans this emits UE Mannequin names with
	 * the side as a suffix (clavicle_l), so the result feeds the skeleton/mesh/physics nodes
	 * without renaming.
	 */
	Biped          = 5 UMETA(DisplayName = "Biped")
};

/**
 * Assigns anatomical bone names to a medial skeleton, for any of five body plans.
 *
 * Replaces the six separate naming nodes (BipedBoneNaming, QuadrupedBoneNaming,
 * DragonBoneNaming, MultiLeggedBoneNaming, RadialLimbBoneNaming, SegmentedBodyBoneNaming).
 * Those remain registered but deprecated so existing graphs keep loading; new work should use
 * this node.
 *
 * Only the properties relevant to the selected BodyPlan are editable.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FBoneNamingDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FBoneNamingDataflowNode,
		"BoneNaming",
		"Skeleton",
		"Bone Naming Rename Skeleton Biped Quadruped Dragon Winged Spider Centipede Millipede Caterpillar Limb Spine Legs Wings Tail Neck")

private:
	/**
	 * Input skeleton, and the named skeleton as output. One property for both, so a disabled node
	 * passes its input straight through.
	 */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Skeleton", DataflowIntrinsic))
	FDataflowSkeleton Skeleton;

	/** Which body plan to classify the input skeleton against. */
	UPROPERTY(EditAnywhere, Category = "Body Plan")
	EBoneNamingBodyPlan BodyPlan = EBoneNamingBodyPlan::Quadruped;

	/** Mirror each limb pair about the body's midline so left and right are exact counterparts. */
	UPROPERTY(EditAnywhere, Category = "Body Plan",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Biped"))
	bool bSymmetrizeBiped = true;

	/**
	 * Swap which side is named _l.
	 *
	 * The feet fix the lateral axis but not its sign, and with no template to compare against the
	 * convention is SK_Mannequin's: left is +X. A character authored facing the other way needs
	 * this - getting it wrong mirrors the entire rig.
	 */
	UPROPERTY(EditAnywhere, Category = "Body Plan",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Biped"))
	bool bFlipBipedLeftRight = false;

	// -- Naming -------------------------------------------------------------------

	/** Names applied root-to-tip for each foreleg. Extra bones get the last name plus a suffix. */
	UPROPERTY(EditAnywhere, Category = "Naming",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	TArray<FString> ForeLegJointNames;

	/** Names applied root-to-tip for each hindleg. Extra bones get the last name plus a suffix. */
	UPROPERTY(EditAnywhere, Category = "Naming",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	TArray<FString> HindLegJointNames;

	/** Names applied root-to-tip for each wing's main chain. Bones beyond become wing_finger_NN. */
	UPROPERTY(EditAnywhere, Category = "Naming",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	TArray<FString> WingJointNames;

	/** Names assigned proportionally along each limb chain, root to tip. */
	UPROPERTY(EditAnywhere, Category = "Naming",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::RadialLimb"))
	TArray<FString> LimbJointNames;

	// -- Counts -------------------------------------------------------------------

	/**
	 * Optional override. 0 (default) derives the leg count from bilateral symmetry - limbs come in
	 * mirrored lateral pairs, so counting the pairs at each hub answers it. Set > 0 only to cap a
	 * creature the pairing gets wrong.
	 */
	UPROPERTY(EditAnywhere, Category = "Counts", meta = (ClampMin = "0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	int32 NumLegs = 0;

	/** Number of joints per leg chain. */
	UPROPERTY(EditAnywhere, Category = "Counts",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped || BodyPlan == EBoneNamingBodyPlan::SegmentedBody"))
	int32 NumLegJoints = 5;

	/**
	 * Optional override, same convention as NumLegs. 0 (default) derives the wing count by
	 * splitting the chest limb pairs at their largest tip-height gap: wings sit high, legs low.
	 */
	UPROPERTY(EditAnywhere, Category = "Counts", meta = (ClampMin = "0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	int32 NumWings = 0;

	/** Number of wing-tip finger bones when the input chain is longer than WingJointNames. */
	UPROPERTY(EditAnywhere, Category = "Counts", meta = (ClampMin = "1",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	int32 WingFingerCount = 3;

	/** 0 (default) preserves input spine bone positions. > 0 synthesizes N evenly-spaced bones. */
	UPROPERTY(EditAnywhere, Category = "Counts", meta = (ClampMin = "0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	int32 SpineJointCount = 0;

	/** 0 (default) preserves input neck bone positions. > 0 synthesizes N evenly-spaced bones. */
	UPROPERTY(EditAnywhere, Category = "Counts", meta = (ClampMin = "0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	int32 NeckJointCount = 0;

	/** 0 (default) matches the input tail length. > 0 arc-length resamples to that count. */
	UPROPERTY(EditAnywhere, Category = "Counts", meta = (ClampMin = "0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	int32 TailJointCount = 0;

	/**
	 * Synthesized toes fanned forward from the foot, used only as a fallback when the input
	 * foot has no children at all. 0 (default) preserves whatever the input provides.
	 */
	UPROPERTY(EditAnywhere, Category = "Counts", meta = (ClampMin = "0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	int32 ToeCountPerFoot = 0;

	/**
	 * Off-chain subtrees this size or smaller are treated as spikes / horns / frills and are
	 * discounted when finding the pelvis and chest hubs (Quadruped) or the limb attachments
	 * (Biped). 0 reproduces plain adjacency degree.
	 */
	UPROPERTY(EditAnywhere, Category = "Counts", meta = (ClampMin = "0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped || BodyPlan == EBoneNamingBodyPlan::Biped"))
	int32 SpikeMaxBoneCount = 2;

	/**
	 * If > 0, each limb or leg chain is trimmed to at most this many joints by repeatedly
	 * removing the most-collinear interior bone. 0 disables trimming.
	 */
	UPROPERTY(EditAnywhere, Category = "Counts", meta = (ClampMin = "0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::RadialLimb || BodyPlan == EBoneNamingBodyPlan::SegmentedSpine"))
	int32 MaxJointsPerChain = 0;

	/** If > 0, the body chain is trimmed to at most this many joints. 0 keeps all body bones. */
	UPROPERTY(EditAnywhere, Category = "Counts", meta = (ClampMin = "0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::RadialLimb"))
	int32 MaxBodyJoints = 0;

	// -- Classification -----------------------------------------------------------

	/**
	 * |lateral| / body length below which a branch counts as midline - a neck, tail or dorsal
	 * stub rather than a limb. Measured necks and tails sit at or below 0.026 while genuine limbs
	 * start around 0.065, so the default separates them with margin.
	 */
	UPROPERTY(EditAnywhere, Category = "Classification", meta = (ClampMin = "0.0", ClampMax = "1.0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	float MidlineLateralFraction = 0.05f;

	/**
	 * Minimum gap in chain-tip height (as a fraction of the skeleton's Z span) between consecutive
	 * limb pairs before the upper group is named as wings. Wings sit far above legs on the same
	 * creature; raising this makes wing detection stricter, and a large value disables it.
	 */
	UPROPERTY(EditAnywhere, Category = "Classification", meta = (ClampMin = "0.0", ClampMax = "1.0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	float MinWingHeightGap = 0.15f;

	/** Fraction of the skeleton's half-width beyond which a bone counts as lateral, not central. */
	UPROPERTY(EditAnywhere, Category = "Classification", meta = (ClampMin = "0.0", ClampMax = "1.0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::RadialLimb || BodyPlan == EBoneNamingBodyPlan::SegmentedBody"))
	float LateralThreshold = 0.25f;

	// ArmLegSplitHeight went with the Biped plan. It was already dead - declared but read by
	// nothing since the plans converged - so nothing needed rewiring to drop it.

	/** Enable if the two body ends appear swapped in the output - flips the detected body axis. */
	UPROPERTY(EditAnywhere, Category = "Classification",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped || BodyPlan == EBoneNamingBodyPlan::SegmentedBody"))
	bool bFlipBodyAxis = false;

	/** If true, spine_01 lands at the rear of the creature and numbering runs back to front. */
	UPROPERTY(EditAnywhere, Category = "Classification",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::SegmentedSpine"))
	bool bReverseSpineDirection = true;

	// -- Placement ----------------------------------------------------------------

	/** Raises the chest bone in world Z, on top of the input chest height. */
	UPROPERTY(EditAnywhere, Category = "Placement",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	float ChestRaiseZ = 0.0f;

	/** Shifts the chest toward the head along the spine axis, in world units. */
	UPROPERTY(EditAnywhere, Category = "Placement",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	float ChestForwardOffset = 0.0f;

	/** When true, the clavicle is raised to chest Z and the upperarm lerped toward it. */
	UPROPERTY(EditAnywhere, Category = "Placement",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	bool bRaiseClavicles = false;

	/** Upperarm Z lerp when bRaiseClavicles is true. 0 = input clavicle Z, 1 = chest Z. */
	UPROPERTY(EditAnywhere, Category = "Placement", meta = (ClampMin = "0.0", ClampMax = "1.0",
		EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped && bRaiseClavicles"))
	float ClavicleRaiseFraction = 0.75f;

	/** When true, each hindleg's thigh is raised to pelvis Z. Other bones stay at input. */
	UPROPERTY(EditAnywhere, Category = "Placement",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	bool bRaiseThighs = false;

	/**
	 * Mirrors each left/right limb pair against itself: Z averaged, |Y| averaged with each
	 * side's sign kept, X untouched. Produces a perfectly symmetric rig from a slightly
	 * asymmetric input; the deprecated QuadrupedBoneNaming node always enables it.
	 */
	UPROPERTY(EditAnywhere, Category = "Placement",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	bool bSymmetrizeLegPairs = false;

	/**
	 * Trims each leg chain to NumLegJoints. Bones past the cap come through under their input
	 * names via the leg tip - good for real toes and claws, but it surfaces raw bone names on
	 * inputs with long leg chains. Disable to absorb the overflow instead.
	 */
	UPROPERTY(EditAnywhere, Category = "Placement",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	bool bCapLegChains = true;

	/**
	 * Replaces each limb chain with exactly MaxJointsPerChain joints evenly arc-length spaced
	 * from the attachment point to the tip. Requires MaxJointsPerChain > 0.
	 */
	UPROPERTY(EditAnywhere, Category = "Placement",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::RadialLimb"))
	bool bEvenlySpaceJoints = false;

	/** Makes the body bone nearest the limb-attachment centroid the skeleton root. */
	UPROPERTY(EditAnywhere, Category = "Placement",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::RadialLimb"))
	bool bRerootAtBodyHub = false;

	// -- Overrides ----------------------------------------------------------------

	/** Exact input bone name to force as the head. Leave empty to auto-detect. */
	UPROPERTY(EditAnywhere, Category = "Overrides",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	FString HeadBoneOverride;

	/** Exact input bone name to force as the chest hub, bypassing degree auto-detection. */
	UPROPERTY(EditAnywhere, Category = "Overrides",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	FString ChestBoneOverride;

	/** Exact input bone name to force as the pelvis hub, bypassing degree auto-detection. */
	UPROPERTY(EditAnywhere, Category = "Overrides",
		meta = (EditCondition = "BodyPlan == EBoneNamingBodyPlan::Quadruped"))
	FString PelvisBoneOverride;

public:
	FBoneNamingDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;
};
