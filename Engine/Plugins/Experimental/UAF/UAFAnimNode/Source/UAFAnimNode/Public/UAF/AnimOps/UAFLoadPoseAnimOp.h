// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"

#include "UAFLoadPoseAnimOp.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// Push a pose onto the stack from the provided FPoseValueBundlePtr.
	USTRUCT()
	struct FUAFLoadPoseAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFLoadPoseAnimOp)

		UE_API FUAFLoadPoseAnimOp();
		UE_API virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

		// Sets the Source Pose Value Bundle to load the pose from
		UE_API void SetPoseValueBundlePtr(const FPoseValueBundlePtr& InPoseValueBundlePtr);

	private:
		
		// Pose value bundle to push onto the stack
		FPoseValueBundlePtr PoseValueBundlePtr;
	};
}

#undef UE_API
