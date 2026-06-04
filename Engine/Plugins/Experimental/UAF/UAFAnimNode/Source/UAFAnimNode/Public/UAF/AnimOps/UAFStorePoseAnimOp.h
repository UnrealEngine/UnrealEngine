// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"

#include "UAFStorePoseAnimOp.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// Pops a pose off the stack and stores it in the provided FPoseValueBundle.
	USTRUCT()
	struct FUAFStorePoseAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFStorePoseAnimOp)

		UE_API FUAFStorePoseAnimOp();
		UE_API virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

		// Sets the Target Pose Value Bundle Ptr to store the pose in
		UE_API void SetPoseValueBundlePtr(const FPoseValueBundlePtr& PoseValueBundlePtr);

	private:
		
		// Pose value bundle to store the pose in
		FPoseValueBundlePtr PoseValueBundlePtr;
	};
}

#undef UE_API
