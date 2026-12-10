// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/AnimNodeBase.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "InverseMuscleActivationPoseEvaluator.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "AnimNode_InverseMuscleActivation.generated.h"

class UDeformableAsset;

UENUM(BlueprintType)
enum class EInverseMuscleActivationForceSpace : uint8
{
	/** The force is expressed in world space and rotated into component space. */
	World,
	/** The force is already expressed in component space. */
	Component,
};

/** External point force held by the muscles, e.g. the weight of an object carried in a hand. */
USTRUCT(BlueprintType)
struct FInverseMuscleActivationExternalForce
{
	GENERATED_BODY()

	/** Skeleton bone the force is applied to. Bones that are not in the deformable collection load the joints of their closest collection ancestor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "External Force")
	FName BoneName;

	/**
	 * Force, in the units of the baked bone mass times gravity: kg cm/s^2 with masses in kg and gravity in cm/s^2, so 1 N = 100.
	 * Prefer HeldMass for a carried weight.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "External Force")
	FVector Force = FVector::ZeroVector;

	/** Space Force is expressed in. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "External Force")
	EInverseMuscleActivationForceSpace ForceSpace = EInverseMuscleActivationForceSpace::World;

	/** Mass (kg) held at the application point; adds HeldMass * Gravity to Force. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "External Force", meta = (ClampMin = "0"))
	float HeldMass = 0.f;

	/** Application point, in the local space of the bone (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "External Force")
	FVector LocalOffset = FVector::ZeroVector;
};

/**
 * Computes, every frame, the muscle activations that statically hold the current pose against gravity and external forces
 * (inverse muscle activation, Han et al. 2024) and writes them as animation curves, so consumers such as the ML Deformer can read
 * them with GetCurveValue without running the flesh solver.
 *
 * Reads the inverse muscle activation rig from a flesh model of a deformable asset. The collection should carry the data written by
 * the BakeInverseMuscleActivation dataflow node (per streamline point bone weights and per bone mass/center of mass).
 *
 * Everything is evaluated in component space from the current pose: streamline points are linear blend skinned with the baked weights,
 * joint pivots are the joint bone positions and the gravity torque comes from the baked per bone masses. The in-solver path instead uses
 * the simulated vertices of the previous frame in solver local space, so the two results differ by design (one frame of lag, flesh
 * deformation and dynamics, per vertex versus per bone mass distribution).
 *
 * Thread safety: the node keeps per-instance scratch buffers that Evaluate_AnyThread reuses; one node instance is only ever evaluated
 * by one anim instance at a time. The immutable rig is shared across instances that read the same collection.
 */
USTRUCT(BlueprintInternalUseOnly)
struct FAnimNode_InverseMuscleActivation : public FAnimNode_Base
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Links)
	FPoseLink Source;

	/** Deformable asset holding the flesh collection with the inverse muscle activation setup. Read only. */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (NeverAsPin))
	TObjectPtr<UDeformableAsset> DeformableAsset;

	/** Simulation model (piece) of the deformable asset to read. Must be a flesh model. */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (NeverAsPin, ClampMin = "0"))
	int32 ModelIndex = 0;

	/** Collection LOD of the model to read. */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (NeverAsPin, ClampMin = "0"))
	int32 CollectionLODIndex = 0;

	/** Bound activations to [0, 1]. Otherwise activations are only bounded below by 0, and values above 1 flag an unreachable pose. */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (NeverAsPin))
	bool bClampActivationToOne = true;

	/**
	 * When the collection lacks the BakeInverseMuscleActivation data, bake it once from a copy of the collection at initialization
	 * (needs the "MuscleStreamlines" tetrahedral bindings, bone weights and masses in the cooked collection). Otherwise the node passes through.
	 */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (NeverAsPin))
	bool bBakeIfMissing = true;

	/** Joint bone -> distal bone (e.g. ulna_l -> hand_l): the joint only balances the torque about the normal of its parent-joint-distal plane. */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (NeverAsPin))
	TMap<FName, FName> HingeJoints;

	/** Scales the passive (stretch) tension of every muscle; 0 keeps only the active term. */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (NeverAsPin, ClampMin = "0"))
	float PassiveScale = 1.f;

	/** Gravity acceleration in world space (cm/s^2). It is rotated into component space; component scale is ignored. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Forces, meta = (PinHiddenByDefault))
	FVector Gravity = FVector(0., 0., -980.);

	/** External point forces the muscles must hold in addition to gravity. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Forces, meta = (PinHiddenByDefault))
	TArray<FInverseMuscleActivationExternalForce> ExternalForces;

	/** Prefix added to every output curve name that is not overridden. */
	UPROPERTY(EditAnywhere, Category = Curves, meta = (NeverAsPin))
	FString CurveNamePrefix;

	/** Output curve name per collection MuscleActivationCurveName. Overrides the prefix. Muscles without a curve name are never written. */
	UPROPERTY(EditAnywhere, Category = Curves, meta = (NeverAsPin))
	TMap<FName, FName> CurveNameOverrides;

	/** Blend between the incoming curve values (0) and the computed activations (1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Curves, meta = (PinShownByDefault, ClampMin = "0", ClampMax = "1"))
	float Alpha = 1.f;

	//~ Begin FAnimNode_Base interface
	CHAOSDEFORMABLEANIMATION_API virtual void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
	CHAOSDEFORMABLEANIMATION_API virtual void CacheBones_AnyThread(const FAnimationCacheBonesContext& Context) override;
	CHAOSDEFORMABLEANIMATION_API virtual void Update_AnyThread(const FAnimationUpdateContext& Context) override;
	CHAOSDEFORMABLEANIMATION_API virtual void Evaluate_AnyThread(FPoseContext& Output) override;
	CHAOSDEFORMABLEANIMATION_API virtual void GatherDebugData(FNodeDebugData& DebugData) override;
	//~ End FAnimNode_Base interface

private:
	/** Pose to solver inputs and solve, shared with the offline editor evaluation. */
	UE::Chaos::Deformable::FInverseMuscleActivationPoseEvaluator Evaluator;
};
