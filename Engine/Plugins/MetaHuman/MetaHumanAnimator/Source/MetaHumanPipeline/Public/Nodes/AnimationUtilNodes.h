// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Pipeline/Node.h"
#include "Pipeline/PipelineData.h"

#define UE_API METAHUMANPIPELINE_API

namespace UE::MetaHuman::Pipeline
{

// Merge two sets of AnimationData together. The node takes two FFrameAnimationData's as input.
// The output is a copy of the first FFrameAnimationData but with its AnimationData updated 
// using the controls present in the second FFrameAnimationData's AnimationData. If the second
// set of AnimationData contains a key not present in the first, then an error occurs. However,
// the second set of AnimationData can be a sub-set of the first.
 
class FAnimationMergeNode : public FNode
{
public:

	UE_API FAnimationMergeNode(const FString& InName);

	UE_API virtual bool Process(const TSharedPtr<FPipelineData>& InPipelineData) override;

	FString Animation0Name = "animation0"; // User friendly name of animation inputs used for logging
	FString Animation1Name = "animation1";

	enum ErrorCode
	{
		UnknownControlValue = 0
	};
};

// Combine the head pose of one animation with the animation curves of another. The node takes two FFrameAnimationData's
// as input. The output is a copy of the first FFrameAnimationData (head pose and mesh data) but with its animation curves
// replaced by those of the second FFrameAnimationData. If the first input is invalid then so is the output. If only the
// second is invalid then the output is a copy of the first.
//
// The second input's curves are expected to be rig raw controls (CTRL_expressions_*), e.g. from the realtime solver and
// its smoothing. Smoothing treats every raw control independently, which leaves the curves in a state the rig cannot
// represent (both halves of a split control non-zero at once, values slightly out of range). So unless the second input
// supplies its own RawAnimationData, its curves are first projected onto the rig (GuiToRawControlsUtils::ProjectRawControlsOntoRig),
// which nets the two halves of each split control and clamps to the control's range. The output then has the projected
// curves as AnimationData, and the same curves with the rig's dotted names as RawAnimationData, which the offline filter reads.

class FHeadPoseAndCurvesMergeNode : public FNode
{
public:

	UE_API FHeadPoseAndCurvesMergeNode(const FString& InName);

	UE_API virtual bool Process(const TSharedPtr<FPipelineData>& InPipelineData) override;
};

}

#undef UE_API
