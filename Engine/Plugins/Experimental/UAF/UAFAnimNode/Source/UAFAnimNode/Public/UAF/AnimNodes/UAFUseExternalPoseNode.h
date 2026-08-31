// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ReferencePose.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UAF/AnimOpCore/UAFAnimOpArrayView.h"
#include "UAF/AnimOps/UAFRetargetMethodDesc.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UAF/ValueRuntime/ValueBundle.h"
#include "Variables/AnimNextVariableReference.h"

#include "UAFUseExternalPoseNode.generated.h"

#define UE_API UAFANIMNODE_API

struct FAnimNextGraphLODPose;

namespace UE::UAF
{

/**
 * FUAFUseExternalPoseAnimOp
 * A leaf AnimOp that pushes a cached pose value bundle onto the evaluation stack, converting
 * LOD pose inputs into pose value bundles first.
 * The cached pointers are set by FUAFUseExternalPoseNode during PreUpdate because variable
 * access is only available during the update phase, not during the evaluation phase.
 * If no data is available, an empty bundle (reference pose) is pushed instead.
 */
USTRUCT()
struct FUAFUseExternalPoseAnimOp : public FUAFAnimOp
{
	GENERATED_BODY()
	UAF_DECLARE_ANIMOP(FUAFUseExternalPoseAnimOp)

	UE_API FUAFUseExternalPoseAnimOp();

	UE_API virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

	/**
	 * Cached data set by FUAFUseExternalPoseNode::PreUpdate each frame.
	 * Non-owning pointers, only valid for the current evaluation cycle.
	 */
	const FValueBundle* CachedBundle = nullptr;
	const FAnimNextGraphLODPose* CachedLODPose = nullptr;
	const TReferencePose<FDefaultAllocator, FDefaultSetAllocator>* TargetRefPose = nullptr;
	
	/** Converts an FAnimNextGraphLODPose into a FPoseValueBundleStack, with optional skeleton remapping. */
	static void ConvertLODPoseToValueBundle(const FAnimNextGraphLODPose& InputPose,
		const TReferencePose<FDefaultAllocator, FDefaultSetAllocator>* TargetRefPose,
		FPoseValueBundleStack& OutValueBundle);
};

/**
 * FUAFUseExternalPoseNodeDesc
 * Serializable data for the use external pose anim node.
 */
USTRUCT(DisplayName = "Use External Pose")
struct FUAFUseExternalPoseNodeDesc : public FUAFAnimNodeDesc
{
	GENERATED_BODY()

	/** The graph variable to read the input pose from. */
	UPROPERTY(EditAnywhere, Category = Properties, meta = (AllowedType = FUAFValueBundle, ShowOnNode))
	FAnimNextVariableReference InputPose;

	/** The retarget method applied to the input pose. Unset means plain remapping. */
	UPROPERTY(EditAnywhere, Category = Properties, meta = (ExcludeBaseStruct, ShowOnNode))
	TInstancedStruct<FUAFRetargetMethodDesc> RetargetMethod;

	UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
};

/**
 * FUAFUseExternalPoseNode
 * An AnimNode leaf that reads a FUAFValueBundle from a graph variable during PreUpdate and pushes it onto the evaluation stack via FUAFUseExternalPoseAnimOp.
 */
struct FUAFUseExternalPoseNode : public FUAFAnimNode
{
	UE_API FUAFUseExternalPoseNode(FUAFAnimGraphUpdateContext& Context, const FUAFUseExternalPoseNodeDesc& InData);

	// FUAFAnimNode interface
	virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override { return nullptr; }
	UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;

#if UAF_TRACE_ENABLED
	UE_API virtual FString GetDebugName() const override;
	UE_API virtual UStruct* GetDebugStruct() const override;
#endif

private:
	/** Sets the chained retarget method op (nullptr means plain remapping) and refreshes the post-anim-op chain. */
	void ApplyRetargetMethodOp(TUniquePtr<FUAFAnimOp>&& Op);

	/** The AnimOp that pushes the cached bundle onto the eval stack. */
	FUAFUseExternalPoseAnimOp ExternalPoseOp;

	/**
	 * Source bind pose pointer for the retarget method op, refreshed every frame in PreUpdate.
	 * TODO: Remove this pointer once input poses are value bundles and the LOD pose path is gone. The op
	 * can then read the source named set from its input bundle and the target one from the evaluation context.
	 */
	const FReferencePose* SourceRefPose = nullptr;

	/** The retarget method op created from the desc, nullptr means plain remapping. */
	TUniquePtr<FUAFAnimOp> RetargetMethodOp;

	/**
	 * The authored node desc, outlives this instance per the FUAFAnimNodeDesc contract.
	 * PreUpdate reads the input pose and the retarget method through it.
	 */
	const FUAFUseExternalPoseNodeDesc* NodeDesc = nullptr;

	/** Op chain storage when a retarget op is chained. */
	TArray<FUAFAnimOp*, TInlineAllocator<2>> PostAnimOps;
	FUAFAnimOpArrayView PostAnimOpsView;
};

} // namespace UE::UAF

#undef UE_API
