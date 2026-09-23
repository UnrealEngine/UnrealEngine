// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ReferencePose.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UAF/ValueRuntime/ValueBundle.h"

#include "UAFUseExternalPoseAnimOp.generated.h"

#define UE_API UAFANIMNODE_API

struct FAnimNextGraphLODPose;

namespace UE::UAF
{

class FPoseValueBundleSnapshot;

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
	const FAnimNextGraphLODPose* CachedLODPose = nullptr;
	const TReferencePose<FDefaultAllocator, FDefaultSetAllocator>* TargetRefPose = nullptr;

	/** An owned pose, read back through GetPose() so a foreign schema is rejected. */
	const FPoseValueBundleSnapshot* CachedPoseSnapshot = nullptr;

	/** Converts an FAnimNextGraphLODPose into a FPoseValueBundleStack, with optional skeleton remapping. */
	static void ConvertLODPoseToValueBundle(const FAnimNextGraphLODPose& InputPose,
		const TReferencePose<FDefaultAllocator, FDefaultSetAllocator>* TargetRefPose,
		FPoseValueBundleStack& OutValueBundle);
};

} // namespace UE::UAF

#undef UE_API
