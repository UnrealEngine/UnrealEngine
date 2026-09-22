// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimMixerNodes/MovieSceneAnimMixerOpNode.h"
#include "CoreTypes.h"
#include "EvaluationVM/EvaluationTask.h"
#include "UAF/ValueRuntime/ValueBundle.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UObject/ObjectPtr.h"

#include "MovieSceneAnimMixerBlendOps.generated.h"

class UMirrorDataTable;
class USkeleton;
struct FAnimNextGraphLODPose;

namespace UE::MovieScene
{

/** Blends its second input into its first per bone, against weights the mask system accumulated. */
struct FMovieSceneMaskedLayerBlendAnimOp : public UE::UAF::FUAFAnimOp
{
	MOVIESCENEANIMMIXER_API FMovieSceneMaskedLayerBlendAnimOp();

	MOVIESCENEANIMMIXER_API virtual void EvaluateValues(UE::UAF::FUAFAnimOpValueEvaluator& Evaluator) override;

	TArray<float> BoneWeights;
	TMap<FName, float> CurveWeights;
	TMap<FName, float> AttributeWeights;
	TWeakObjectPtr<USkeleton> MaskSkeleton;
	float LayerWeight = 1.0f;

private:

	/** Rebuilt when the pose's shape changes, since the weights are bound to its bone set. */
	TOptional<UE::UAF::FValueBundleHeap> PerValueWeights;

	/** Restores the share of the pose beneath that bones outside the mask's weight array keep. */
	TOptional<UE::UAF::FValueBundleHeap> UnmaskedBaseWeights;
};

} // namespace UE::MovieScene

/** Scales the pose it wraps. Seeds a weighted average across overlapping sections. */
USTRUCT()
struct FMovieSceneBlendOverwriteOpDesc : public FMovieSceneAnimMixerOpDesc
{
	GENERATED_BODY()

	MOVIESCENEANIMMIXER_API virtual TUniquePtr<UE::UAF::FUAFAnimOp> CreateOp() const override;
	MOVIESCENEANIMMIXER_API virtual void RefreshOp(UE::UAF::FUAFAnimOp& Op) const override;

	float Scale = 1.0f;
};

/**
 * Blends the layer it wraps into the pose beneath it, per bone, against a mask.
 *
 * The weights are what the mask system accumulated across every mask section contributing to the
 * layer, which is why they arrive as an array rather than as a mask asset: no single asset describes
 * two masks eased against each other.
 */
USTRUCT()
struct FMovieSceneMaskedLayerBlendOpDesc : public FMovieSceneAnimMixerOpDesc
{
	GENERATED_BODY()

	MOVIESCENEANIMMIXER_API virtual TUniquePtr<UE::UAF::FUAFAnimOp> CreateOp() const override;
	MOVIESCENEANIMMIXER_API virtual void RefreshOp(UE::UAF::FUAFAnimOp& Op) const override;

	/**
	 * How much of the layer each bone takes, indexed by bone on MaskSkeleton.
	 *
	 * 1 passes the layer through, 0 keeps the pose beneath. The layer's own weight is applied on top
	 * of these rather than baked into them, so a bone the mask does not mention still fades with the
	 * layer.
	 */
	TArray<float> BoneWeights;

	/** The skeleton BoneWeights is indexed against, used to match bones to the pose being blended. */
	TWeakObjectPtr<USkeleton> MaskSkeleton;

	/**
	 * How much of the layer each named curve takes, for the curves the mask damps.
	 *
	 * A curve the mask does not mention is not listed and takes the layer whole, which is what an
	 * unmasked blend does to every value.
	 */
	TMap<FName, float> CurveWeights;

	/** How much of the layer each named custom attribute takes, on the same terms as CurveWeights. */
	TMap<FName, float> AttributeWeights;

	float LayerWeight = 1.0f;
};

/** Renormalizes rotations after a run of unnormalized accumulation. */
USTRUCT()
struct FMovieSceneSanitizeOpDesc : public FMovieSceneAnimMixerOpDesc
{
	GENERATED_BODY()

	MOVIESCENEANIMMIXER_API virtual TUniquePtr<UE::UAF::FUAFAnimOp> CreateOp() const override;
};

/** Mirrors the pose it wraps. */
USTRUCT()
struct FMovieSceneMirrorOpDesc : public FMovieSceneAnimMixerOpDesc
{
	GENERATED_BODY()

	MOVIESCENEANIMMIXER_API virtual TUniquePtr<UE::UAF::FUAFAnimOp> CreateOp() const override;
	MOVIESCENEANIMMIXER_API virtual void RefreshOp(UE::UAF::FUAFAnimOp& Op) const override;

	UPROPERTY()
	TObjectPtr<UMirrorDataTable> MirrorDataTable;
};

/**
 * Adds this contribution to the running average beneath it.
 *
 * A modifier rather than a two-input node: its own pose comes from the child it wraps, and the total
 * it blends into is whatever the contributions before it left on the stack.
 */
USTRUCT()
struct FMovieSceneAccumulateOpDesc : public FMovieSceneAnimMixerOpDesc
{
	GENERATED_BODY()

	MOVIESCENEANIMMIXER_API virtual TUniquePtr<UE::UAF::FUAFAnimOp> CreateOp() const override;
	MOVIESCENEANIMMIXER_API virtual void RefreshOp(UE::UAF::FUAFAnimOp& Op) const override;

	float Scale = 0.0f;
};

/** Applies this contribution as an additive on top of what is beneath it. */
USTRUCT()
struct FMovieSceneApplyAdditiveOpDesc : public FMovieSceneAnimMixerOpDesc
{
	GENERATED_BODY()

	MOVIESCENEANIMMIXER_API virtual TUniquePtr<UE::UAF::FUAFAnimOp> CreateOp() const override;
	MOVIESCENEANIMMIXER_API virtual void RefreshOp(UE::UAF::FUAFAnimOp& Op) const override;

	float Weight = 1.0f;
};

/** Blends this contribution over what is beneath it while keeping root motion authoritative. */
USTRUCT()
struct FMovieSceneBlendTwoPreserveRootMotionOpDesc : public FMovieSceneAnimMixerOpDesc
{
	GENERATED_BODY()

	MOVIESCENEANIMMIXER_API virtual TUniquePtr<UE::UAF::FUAFAnimOp> CreateOp() const override;
	MOVIESCENEANIMMIXER_API virtual void RefreshOp(UE::UAF::FUAFAnimOp& Op) const override;

	float Weight = 0.0f;
};

/**
 * Blends one of its two children over the other while keeping root motion authoritative.
 *
 * The two-input form, for a crossfade whose sides are both its own children rather than something
 * left on the stack by an earlier contribution.
 */
USTRUCT()
struct FMovieSceneBlendTwoPreserveRootMotionCombineDesc : public FMovieSceneAnimMixerCombineDesc
{
	GENERATED_BODY()

	MOVIESCENEANIMMIXER_API virtual TUniquePtr<UE::UAF::FUAFAnimOp> CreateOp() const override;
	MOVIESCENEANIMMIXER_API virtual void RefreshOp(UE::UAF::FUAFAnimOp& Op) const override;

	float Weight = 0.0f;
};

/** Contributes the skeleton's reference pose. Used to seed a self-contained program. */
USTRUCT()
struct FMovieSceneReferencePoseDesc : public UE::UAF::FUAFAnimNodeDesc
{
	GENERATED_BODY()

	MOVIESCENEANIMMIXER_API virtual UE::UAF::FUAFAnimNodePtr CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const override;
};

/**
 * Stands in for the pose the mixer layers on top of.
 *
 * Whatever hosts the mixer grafts its own pose here: an injection site gives it the subtree that was
 * already at that point in the host graph, so the mixer blends over the gameplay animation playing
 * there rather than replacing it. Produces a reference pose only while nothing has been grafted,
 * which is the genuinely self-contained case such as a bake or a bus.
 */
USTRUCT()
struct FMovieSceneMixerBasePoseDesc : public UE::UAF::FUAFModifierAnimNodeDesc
{
	GENERATED_BODY()

	MOVIESCENEANIMMIXER_API virtual UE::UAF::FUAFAnimNodePtr CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const override;
};

namespace UE::MovieScene
{

/**
 * Replaces the empty pose beneath it with one supplied from outside the tree, bones, curves and
 * custom attributes alike.
 *
 * Pushes a reference pose while no pose is set.
 */
struct FMovieSceneExternalPoseAnimOp : public UE::UAF::FUAFAnimOp
{
	MOVIESCENEANIMMIXER_API FMovieSceneExternalPoseAnimOp();

	MOVIESCENEANIMMIXER_API virtual void EvaluateValues(UE::UAF::FUAFAnimOpValueEvaluator& Evaluator) override;

	/** Non-owning, and only valid for the evaluation it was set for. */
	const FAnimNextGraphLODPose* Pose = nullptr;
};

/**
 * Contributes the reference pose of whatever the evaluation context is producing values for.
 *
 * The bundle is fully initialised, which is what separates this from a null op: a null op pushes no
 * values at all, and everything downstream that meets one skips the blend rather than blending
 * against bind pose transforms.
 */
struct FMovieSceneReferencePoseAnimOp : public UE::UAF::FUAFAnimOp
{
	MOVIESCENEANIMMIXER_API FMovieSceneReferencePoseAnimOp();

	/** Holds no state between evaluations, so every leaf that needs one can share this instance. */
	MOVIESCENEANIMMIXER_API static FMovieSceneReferencePoseAnimOp* Get();

	MOVIESCENEANIMMIXER_API virtual void EvaluateValues(UE::UAF::FUAFAnimOpValueEvaluator& Evaluator) override;
};

/** Leaf that contributes a reference pose and nothing else. */
struct FMovieSceneReferencePoseNode : public UE::UAF::FUAFAnimNode
{
	typedef FMovieSceneReferencePoseDesc DescType;

	MOVIESCENEANIMMIXER_API explicit FMovieSceneReferencePoseNode(
		UE::UAF::FUAFAnimGraphUpdateContext& Context,
		const FMovieSceneReferencePoseDesc& InDesc);
};

/**
 * Passes through the pose grafted beneath the mixer.
 *
 * A host finds this node in the mixer's tree and calls SetChild with the subtree it displaced, which
 * is what makes the mixer layer over the host's animation instead of replacing it.
 *
 * A host that has a pose rather than a subtree, such as an anim graph handing over its output,
 * supplies it with SetExternalPose instead. With neither, this reads as a reference pose.
 */
struct FMovieSceneMixerBasePoseNode : public UE::UAF::FUAFModifierAnimNode
{
	typedef FMovieSceneMixerBasePoseDesc DescType;

	static constexpr UE::UAF::FUAFAnimNodeInterfaceId InterfaceId =
		UE::UAF::FUAFAnimNodeInterfaceId::MakeFromString(TEXT("FMovieSceneMixerBasePoseNode"));

	MOVIESCENEANIMMIXER_API explicit FMovieSceneMixerBasePoseNode(
		UE::UAF::FUAFAnimGraphUpdateContext& Context,
		const FMovieSceneMixerBasePoseDesc& InDesc);

	/**
	 * Supplies the pose the mixer layers over, for a host that evaluates its own animation rather
	 * than exposing it as a subtree.
	 *
	 * The pose must stay alive across the update and evaluation that follow. A grafted subtree takes
	 * precedence, and null restores the reference pose.
	 */
	MOVIESCENEANIMMIXER_API void SetExternalPose(const FAnimNextGraphLODPose* InPose);

	/**
	 * Grafts the subtree the mixer layers over, or detaches it again with null.
	 *
	 * Detaching leaves the modifier's placeholder beneath, so the node goes back to contributing the
	 * external pose or a reference pose.
	 */
	MOVIESCENEANIMMIXER_API void SetGraftedPose(UE::UAF::FUAFAnimGraphUpdateContext& Context, const UE::UAF::FUAFAnimNodePtr& InPose);

	//~ Begin FUAFAnimNode interface
	MOVIESCENEANIMMIXER_API virtual void* GetInterface(
		UE::UAF::FUAFAnimNodeInterfaceId Id,
		UE::UAF::FUAFAnimNodeVisitorStack& VisitorStack) override;
	MOVIESCENEANIMMIXER_API virtual void PreUpdate(UE::UAF::FUAFAnimGraphUpdateContext& Context) override;
	MOVIESCENEANIMMIXER_API virtual void PostUpdate(UE::UAF::FUAFAnimGraphUpdateContext& Context) override;
	//~ End FUAFAnimNode interface

private:

	/** Pushes ExternalPose, or a reference pose when there is none. */
	FMovieSceneExternalPoseAnimOp ExternalPoseOp;

	const FAnimNextGraphLODPose* ExternalPose = nullptr;

	/** Whether a host has grafted a subtree, as opposed to the placeholder the modifier base installs. */
	bool bHasGraftedPose = false;

	/** Whether the graph's own clock was put back for the pose beneath, and so owes the context a pop. */
	bool bRestoredGraphClock = false;
};

} // namespace UE::MovieScene
