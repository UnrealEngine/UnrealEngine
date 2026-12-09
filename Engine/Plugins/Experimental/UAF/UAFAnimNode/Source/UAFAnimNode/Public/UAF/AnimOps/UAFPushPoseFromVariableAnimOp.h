// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UAF/ValueRuntime/ValueBundle.h"

#include "UAFPushPoseFromVariableAnimOp.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// Pushes a pose held by a graph variable onto the eval stack.
	// The node resolves the variable during PreUpdate because variable access is unavailable during evaluation.
	// The value is read during evaluation, so a pose written to the variable earlier in the same pass is pushed.
	// A snapshot is pushed by reference, a legacy LOD pose is converted into an owned bundle, and no pose pushes an empty bundle (reference pose).
	// Neither path performs any retargeting, if retargeting may be required use UseExternalPoseAnimOp.
	USTRUCT()
	struct FUAFPushPoseFromVariableAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFPushPoseFromVariableAnimOp)

		UE_API FUAFPushPoseFromVariableAnimOp();

		UE_API virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

		// Sets the variable whose pose is pushed, or nullptr to push the reference pose.
		// Non-owning, the owner keeps the variable alive for the whole evaluation cycle.
		UE_API void SetPoseVariable(const FUAFValueBundle* InPoseVariable);

	private:
		const FUAFValueBundle* PoseVariable = nullptr;

		// Holds a share of the bundle implementation that the pushed pose points into.
		// A writer overriding the variable later in the pass would otherwise drop the last reference and destroy the pushed pose.
		FUAFValueBundle PinnedValue;
	};
}

#undef UE_API
