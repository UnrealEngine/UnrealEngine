// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"

#include "DeprecatedBoneNamingNodes.generated.h"

/**
 * The six per-creature bone-naming nodes that the unified BoneNaming node replaces.
 *
 * They are still registered, because Dataflow resolves nodes in saved graphs by their
 * registered TYPE NAME string: if "QuadrupedBoneNaming" stops being registered, every graph
 * referencing it silently drops that node along with its pins and parameters
 * (DataflowGraph.cpp, SerializeForLoading -> NewNodeFromRegisteredType returning nullptr).
 *
 * Each is marked Deprecated so it is filtered out of the node palette
 * (DataflowNodeFactory.cpp reads the "Deprecated" metadata; CVar
 * p.Dataflow.FilterDeprecatedNodes, default on). Set that CVar to 0 to see them again.
 *
 * Every UPROPERTY is preserved verbatim - properties deserialize by tagged name against each
 * struct's own UScriptStruct, so renaming or removing one would silently lose asset data. None
 * of these holds any algorithm: each Evaluate fills a plan parameter struct and calls the same
 * shared plan function the unified node uses.
 */

/** Legacy thigh-placement setting of the deprecated QuadrupedBoneNaming node. No longer read. */
UENUM()
enum class EQuadrupedThighPlacement : uint8
{
	Auto      UMETA(DisplayName = "Auto"),
	Synthetic UMETA(DisplayName = "Synthetic (raised + shift by one)"),
	FromInput UMETA(DisplayName = "From Input (use bone positions as-is)")
};

/** Legacy thigh-placement setting of the deprecated DragonBoneNaming node. No longer read. */
UENUM()
enum class EDragonThighPlacement : uint8
{
	Auto      UMETA(DisplayName = "Auto"),
	Synthetic UMETA(DisplayName = "Synthetic (raised + shift by one)"),
	FromInput UMETA(DisplayName = "From Input (use bone positions as-is)")
};

/**
 * Reads bone positions from a skeletal mesh's reference pose and assigns
 * anatomical biped bone names. Lateral chains (legs, arms) are named
 * proportionally by their position within the chain - so the surviving bones
 * after collinear removal map cleanly to thigh/calf/foot/ball/toe and
 * clavicle/upperarm/lowerarm/hand. Central bones use height bands for
 * head/neck/spine/pelvis naming.
 *
 * DEPRECATED - superseded by the unified BoneNaming node (BodyPlan = Biped).
 * Retained, registered and marked Deprecated so graphs that already reference
 * "BipedBoneNaming" keep loading; it is hidden from the node palette and holds no
 * algorithm of its own.
 */
USTRUCT(meta = (Deprecated, DataflowGeometryCollection))
struct FBipedBoneNamingDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FBipedBoneNamingDataflowNode,
		"BipedBoneNaming",
		"Skeleton",
		"Biped Bone Naming Rename Humanoid Skeleton Spine Arms Legs")

private:
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonIn;

	/**
	 * Fraction of the skeleton's half-width beyond which a bone is considered
	 * lateral (left/right limb) rather than central (spine/head/pelvis).
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters",
		meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float LateralThreshold = 0.25f;

	/**
	 * Normalized height (0=bottom, 1=top) below which lateral bones are
	 * treated as leg chains rather than arm chains.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters",
		meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ArmLegSplitHeight = 0.5f;

	UPROPERTY(meta = (DataflowOutput, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FBipedBoneNamingDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;

};

/**
 * Classifies a medial-skeleton quadruped into anatomical regions (spine, neck, forelegs,
 * hindlegs, tail), resamples each chain to the target joint count, and emits a clean
 * FDataflowSkeleton with standard quadruped naming.
 *
 * Expected output hierarchy:
 *   pelvis
 *     spine_01 -> spine_02 -> spine_03 -> chest
 *       l_clavicle -> l_upperarm -> l_lowerarm -> l_hand
 *       r_clavicle -> r_upperarm -> r_lowerarm -> r_hand
 *       neck_01 -> neck_02 -> neck_03 -> head
 *     l_thigh -> l_calf -> l_foot -> l_toe
 *     r_thigh -> r_calf -> r_foot -> r_toe
 *     tail_01 -> tail_02 -> ...
 *
 * DEPRECATED - superseded by the unified BoneNaming node (BodyPlan = Quadruped / Winged).
 * Retained, registered and marked Deprecated so graphs that already reference
 * "QuadrupedBoneNaming" keep loading; it is hidden from the node palette and holds no
 * algorithm of its own.
 */
USTRUCT(meta = (Deprecated, DataflowGeometryCollection))
struct FQuadrupedBoneNamingDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FQuadrupedBoneNamingDataflowNode,
		"QuadrupedBoneNaming",
		"Skeleton",
		"Quadruped Bone Naming Rename Spine Neck Legs Tail Skeleton")

private:
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonIn;

	/** Names applied root-to-tip for each foreleg. Extra bones beyond this list get the last name with a numeric suffix. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	TArray<FString> ForeLegJointNames = { TEXT("clavicle"), TEXT("upperarm"), TEXT("lowerarm"), TEXT("wrist"), TEXT("hand"), TEXT("finger") };

	/** Names applied root-to-tip for each hindleg. Extra bones beyond this list get the last name with a numeric suffix. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	TArray<FString> HindLegJointNames = { TEXT("thigh"), TEXT("calf"), TEXT("foot"), TEXT("ball"), TEXT("toe") };

	/** Total number of legs. Half are detected from the pelvis hub, half from the chest hub. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	int32 NumLegs = 4;

	/** Number of joints per leg chain. Input legs with fewer joints fall back to generic naming. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	int32 NumLegJoints = 5;

	/** Number of spine bones (spine_01..spine_N) evenly spaced between pelvis and chest. The chest is emitted separately as its own bone. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0"))
	int32 SpineJointCount = 2;

	/** Number of neck bones (neck_01..neck_N) evenly spaced between chest and head. The head is emitted separately as its own bone. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0"))
	int32 NeckJointCount = 3;

	/**
	 * Number of tail bones. 0 (default) = match the input skeleton's tail length and emit each
	 * input tail bone at its CompSpace position (tail_01 starts at the first input tail bone,
	 * not at the pelvis). Set to a positive value to override: the input chain is arc-length
	 * resampled to that count (tail_01 still lands at the first input bone, tail_N at the tip).
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0"))
	int32 TailJointCount = 0;

	/** Raises the chest bone in world Z. Tune to your skeleton's scale. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	float ChestRaiseZ = 0.0f;

	/** Shifts the chest toward the head along the spine axis (world units). */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	float ChestForwardOffset = 0.0f;

	/** Controls upperarm height: lerps from the original clavicle Z toward chest Z. 0 = clavicle origin, 1 = chest height. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	float ClavicleRaiseFraction = 0.75f;

	/** Enable if pelvis and chest appear swapped in the output - flips the detected body axis. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	bool bFlipBodyAxis = false;

	/**
	 * Optional manual override for head detection. If non-empty, the input bone with this name
	 * (anywhere in the neck chain) is used as the head, regardless of auto-detection. Leave
	 * empty to let the node pick automatically. Useful when Auto chooses the jaw or a horn tip
	 * because the actual head has no side branches.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString HeadBoneOverride;

	/** Ignored. Kept only so existing graphs keep loading; the shared plan has no thigh-placement step. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	EQuadrupedThighPlacement ThighPlacement = EQuadrupedThighPlacement::Auto;

	UPROPERTY(meta = (DataflowOutput, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FQuadrupedBoneNamingDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;
};

/**
 * Classifies a medial-skeleton dragon (4 legs + 2 wings + neck + tail) into anatomical
 * regions and emits a clean FDataflowSkeleton with standard names.
 *
 * Wing-vs-leg classification at the chest hub is by the angle between world-down (-Z) and
 * the vector from the hub to each branch's chain tip: branches within WingAngleThreshold
 * degrees of straight down are legs. Of the rest, the branch whose first bone points most
 * nearly forward along the spine is the neck; the others are wings.
 *
 * Short off-chain stubs (subtrees with <= SpikeMaxBoneCount bones) are treated as
 * dorsal spikes / frills / horns and dropped - both at the chest/pelvis branch level
 * (so they don't get mis-classified as limbs) and inside EmitSubtree at the tail tip
 * (so they don't leak through as named children).
 *
 * Expected output hierarchy:
 *   pelvis
 *     spine_01..N -> chest
 *       l_clavicle -> ... -> l_finger
 *       r_clavicle -> ... -> r_finger
 *       l_wing_shoulder -> humerus -> radius -> wrist -> wing_finger_01..M
 *       r_wing_shoulder -> humerus -> radius -> wrist -> wing_finger_01..M
 *       neck_01..N -> head
 *     l_thigh -> l_calf -> l_foot -> l_ball -> l_toe
 *       l_toe_01..N            (extra synthesized digits when ToeCountPerFoot > 0)
 *     r_thigh -> r_calf -> r_foot -> r_ball -> r_toe
 *       r_toe_01..N
 *     tail_01..N
 *
 * DEPRECATED - superseded by the unified BoneNaming node (BodyPlan = Quadruped / Winged with NumWings = 2).
 * Retained, registered and marked Deprecated so graphs that already reference
 * "DragonBoneNaming" keep loading; it is hidden from the node palette and holds no
 * algorithm of its own.
 */
USTRUCT(meta = (Deprecated, DataflowGeometryCollection))
struct FDragonBoneNamingDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDragonBoneNamingDataflowNode,
		"DragonBoneNaming",
		"Skeleton",
		"Dragon Bone Naming Rename Wings Legs Tail Neck Skeleton")

private:
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonIn;

	/** Names applied root-to-tip for each foreleg. Extra bones beyond this list get the last name with a numeric suffix. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	TArray<FString> ForeLegJointNames;

	/** Names applied root-to-tip for each hindleg. Extra bones beyond this list get the last name with a numeric suffix. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	TArray<FString> HindLegJointNames;

	/** Names applied root-to-tip for each wing's main chain. Bones beyond this list become wing_finger_01..N. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	TArray<FString> WingJointNames;

	/** Total number of legs. Half attach to the pelvis hub, half to the chest hub. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	int32 NumLegs = 4;

	/** Number of joints per leg chain. Input legs with fewer joints fall back to generic naming. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	int32 NumLegJoints = 5;

	/** Number of wings. Detected at the chest hub among non-leg branches; sorted left-then-right. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0"))
	int32 NumWings = 2;

	/** Number of wing-tip finger bones (membrane spreaders) when the input chain is longer than WingJointNames. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "1"))
	int32 WingFingerCount = 3;

	/**
	 * A chest-hub branch is classified as a LEG when the angle between the hub-to-chain-tip
	 * vector and world-down (-Z) is within this many degrees. Anything beyond is a wing or
	 * neck candidate. Tune up for wings that sag close to horizontal; tune
	 * down for nearly-horizontal forelegs (digitigrade stance).
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0", ClampMax = "90"))
	float WingAngleThreshold = 45.0f;

	/**
	 * Number of synthesized toes to fan forward from the foot bone. 0 (default) = preserve
	 * the entire input hindleg chain and let real input toes / claws come through unchanged.
	 * > 0 = synthesize N evenly-fanned toes as a fallback when the input foot has no
	 * children at all.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0"))
	int32 ToeCountPerFoot = 0;

	/**
	 * 0 (default) = preserve input spine bones at their original positions (renamed
	 * spine_01..N). > 0 = synthesize N evenly-spaced spine bones between pelvis and
	 * chest, ignoring input spine positions.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0"))
	int32 SpineJointCount = 0;

	/**
	 * 0 (default) = preserve input neck bones at their original positions (renamed
	 * neck_01..N). > 0 = synthesize N evenly-spaced neck bones between chest and head.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0"))
	int32 NeckJointCount = 0;

	/**
	 * Number of tail bones. 0 (default) = match the input skeleton's tail length and emit
	 * each input tail bone at its CompSpace position. Positive value = arc-length resample
	 * to that count.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0"))
	int32 TailJointCount = 0;

	/**
	 * Off-chain subtrees with this many bones or fewer are treated as spikes / horns / frills
	 * and dropped from the output. Applied at the chest/pelvis hub (so spikes can't be
	 * mis-classified as a limb) and at the tail tip (so they don't leak through as named
	 * children). Head adornments (eyes, jaw, ears) come through EmitSubtree regardless.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0"))
	int32 SpikeMaxBoneCount = 2;

	UPROPERTY(EditAnywhere, Category = "Parameters")
	float ChestRaiseZ = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Parameters")
	float ChestForwardOffset = 0.0f;

	/**
	 * When true, the foreleg's first output bone (clavicle) is raised to chest Z, and
	 * the second (upperarm) is lerped between the input clavicle Z and the chest Z by
	 * ClavicleRaiseFraction. Matches the QuadrupedBoneNaming node's biped-style remap. Default false
	 * preserves input positions verbatim.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	bool bRaiseClavicles = false;

	/**
	 * When true, the hindleg's first output bone (thigh) is raised to pelvis Z. Subsequent
	 * leg bones stay at their input positions. Default false preserves input positions.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	bool bRaiseThighs = false;

	/** Upperarm Z lerp when bRaiseClavicles is true. 0 = original input clavicle Z; 1 = chest Z. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ClavicleRaiseFraction = 0.75f;

	UPROPERTY(EditAnywhere, Category = "Parameters")
	bool bFlipBodyAxis = false;

	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString HeadBoneOverride;

	/**
	 * Optional manual override for the chest hub. When non-empty, the bone with this exact
	 * input name is used as the chest hub regardless of EffectiveDegree auto-detection.
	 * Use when the algorithm picks a head bone (or some other non-chest bone) as the chest
	 * - typing the actual chest bone's name here bypasses the heuristic entirely.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString ChestBoneOverride;

	/**
	 * Optional manual override for the pelvis hub. Same semantics as ChestBoneOverride -
	 * when set, the bone with this name is used as the pelvis hub. Use alongside or
	 * independently of ChestBoneOverride.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString PelvisBoneOverride;

	/** Ignored. Kept only so existing graphs keep loading; the shared plan has no thigh-placement step. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	EDragonThighPlacement ThighPlacement = EDragonThighPlacement::Auto;

	UPROPERTY(meta = (DataflowOutput, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FDragonBoneNamingDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;
};

/**
 * Names a centipede-style skeleton: one linear body chain along the Y axis with
 * legs branching off the chain.
 *
 *   - Body bones become `spine_01..spine_N`, numbered from the highest-Y end
 *     ("front") to the lowest-Y end ("back"). Use `bReverseSpineDirection` to flip.
 *   - Each branch off a spine bone becomes a "leg" chain. Side is decided by the
 *     leg root's X sign (+X = right, -X = left).
 *   - Leg pair index increments only on spine bones that have at least one leg
 *     attached - segments without legs don't burn a pair number.
 *   - Leg bones are named `l_leg_KK_SS` / `r_leg_KK_SS` where KK is the pair
 *     index (front to back) and SS is the joint index inside the leg chain.
 *   - Any bones not on the spine or in a leg chain are preserved with their
 *     original names, parented to their nearest already-emitted bone.
 *
 * DEPRECATED - superseded by the unified BoneNaming node (BodyPlan = Segmented Spine).
 * Retained, registered and marked Deprecated so graphs that already reference
 * "MultiLeggedBoneNaming" keep loading; it is hidden from the node palette and holds no
 * algorithm of its own.
 */
USTRUCT(meta = (Deprecated, DataflowGeometryCollection))
struct FMultiLeggedBoneNamingDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMultiLeggedBoneNamingDataflowNode,
		"MultiLeggedBoneNaming",
		"Skeleton",
		"Multi Legged Bone Naming Rename Centipede Spine Legs")

private:
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonIn;

	/**
	 * If true (default), `spine_01` lands on the spine bone toward the REAR of the creature
	 * (pelvis end) and numbering goes back-to-front. Flip to false if you want `spine_01`
	 * at the front/head instead. Spine endpoint candidacy is biased toward bones with
	 * extreme Y AND high Z (top of the creature) so a front foot that extends further
	 * forward than the head doesn't accidentally become a spine endpoint.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	bool bReverseSpineDirection = true;

	/**
	 * Max number of bones per leg chain. Legs with more bones get trimmed by iteratively
	 * removing the interior bone whose deflection angle is smallest (most collinear),
	 * which removes "redundant small joints" first. 0 (default) disables trimming.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0"))
	int32 MaxJointsPerLeg = 0;

	UPROPERTY(meta = (DataflowOutput, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FMultiLeggedBoneNamingDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;
};

/**
 * Topology-driven bone naming for multi-limbed creatures (spiders, crabs, etc.).
 * Detects limb chains from the skeleton hierarchy rather than using a fixed
 * left/right split: any sub-tree that branches off the main body trunk becomes
 * a numbered limb chain. Limbs are numbered front-to-back (l1...lN, r1...rN)
 * and joints within each chain are named proportionally from LimbJointNames.
 * MaxJointsPerLimb trims over-long chains per-chain, fixing cases where the
 * global RemoveCollinearBones threshold is too coarse.
 *
 * DEPRECATED - superseded by the unified BoneNaming node (BodyPlan = Radial Limb).
 * Retained, registered and marked Deprecated so graphs that already reference
 * "RadialLimbBoneNaming" keep loading; it is hidden from the node palette and holds no
 * algorithm of its own.
 */
USTRUCT(meta = (Deprecated, DataflowGeometryCollection))
struct FRadialLimbBoneNamingDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FRadialLimbBoneNamingDataflowNode,
		"RadialLimbBoneNaming",
		"Skeleton",
		"Radial Limb Bone Naming Rename Spider Chains Legs")

private:
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonIn;

	/**
	 * Fraction of the skeleton's half-width (X axis) beyond which a chain's
	 * attachment point is considered lateral (limb) rather than central (body).
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters",
		meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float LateralThreshold = 0.25f;

	/**
	 * If > 0, each limb chain is trimmed to at most this many joints by
	 * iteratively removing the most-collinear interior bone. Set to the
	 * expected joint count per limb (e.g. 5 for thigh/calf/foot/ball/toe).
	 * 0 disables trimming. Also sets the joint count when bEvenlySpaceJoints
	 * is enabled.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters",
		meta = (ClampMin = "0"))
	int32 MaxJointsPerLimb = 0;

	/**
	 * When enabled (requires MaxJointsPerLimb > 0), replaces each limb chain
	 * with exactly MaxJointsPerLimb new joints evenly arc-length-spaced from
	 * the attachment point to the tip. Use for tentacle or feeler geometry
	 * where uniform spacing is needed for even skin deformation.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	bool bEvenlySpaceJoints = false;

	/**
	 * If > 0, the body/spine chain is trimmed to at most this many joints by
	 * iteratively removing the most-collinear interior bone. Eliminates dense
	 * or interior body joints from auto-generated skeletons. 0 keeps all body
	 * bones.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters",
		meta = (ClampMin = "0"))
	int32 MaxBodyJoints = 0;

	/**
	 * When enabled, the body bone nearest the centroid of all limb attachment
	 * points becomes the skeleton root. This is the hub bone - the point where
	 * all limbs branch from the trunk - regardless of mesh orientation or which
	 * bone was originally bone 0. Fixes meshes where the original root sits on a
	 * limb rather than the body center.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	bool bRerootAtBodyHub = false;

	/**
	 * Names assigned proportionally along each limb chain, from root to tip.
	 * The first entry maps to the chain root, the last to the tip. Any chain
	 * length maps correctly via proportional rounding.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	TArray<FString> LimbJointNames;

	UPROPERTY(meta = (DataflowOutput, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FRadialLimbBoneNamingDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;

};

/**
 * Classifies a linearly-segmented creature (centipede, millipede, caterpillar) into
 * a numbered body chain with per-segment leg pairs.
 *
 * Body bones are detected by graph degree: any bone connected to 3 or more neighbors
 * (two body-chain neighbors plus at least one leg root) is a body bone. All remaining
 * branches are classified as legs (high lateral fraction) or head/tail sub-trees
 * (low lateral fraction).
 *
 * Output hierarchy:
 *   body_01  (head end)
 *     head
 *     l_leg_01  ->  l_leg_01_2  ->  l_leg_01_3  ...
 *     r_leg_01  ->  r_leg_01_2  ->  r_leg_01_3  ...
 *     body_02
 *       l_leg_02  ...
 *       r_leg_02  ...
 *       ...
 *         body_N  (tail end)
 *           [tail sub-tree with original bone names]
 *
 * DEPRECATED - superseded by the unified BoneNaming node (BodyPlan = Segmented Body).
 * Retained, registered and marked Deprecated so graphs that already reference
 * "SegmentedBodyBoneNaming" keep loading; it is hidden from the node palette and holds no
 * algorithm of its own.
 */
USTRUCT(meta = (Deprecated, DataflowGeometryCollection))
struct FSegmentedBodyBoneNamingDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FSegmentedBodyBoneNamingDataflowNode,
		"SegmentedBodyBoneNaming",
		"Skeleton",
		"Segmented Body Bone Naming Rename Centipede Millipede Caterpillar")

private:
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonIn;

	/** Number of joints emitted per leg chain. Input chains are trimmed to this count; 0 = emit all joints. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	int32 NumLegJoints = 5;

	/** Minimum lateral fraction (0-1) for a branch to be classified as a leg rather than a head/tail sub-tree. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	float LateralThreshold = 0.3f;

	/** Enable if the head and tail appear swapped in the output - flips the detected body axis. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	bool bFlipBodyAxis = false;

	UPROPERTY(meta = (DataflowOutput, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FSegmentedBodyBoneNamingDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;
};
