// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFStorePoseAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

namespace UE::UAF
{
	FUAFStorePoseAnimOp::FUAFStorePoseAnimOp()
	: FUAFAnimOp(1, 0)
	{
		InitializeAs<FUAFStorePoseAnimOp>();
	}

	void FUAFStorePoseAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		// Always pop to keep the stack accounting consistent with the (1,0) input/output.
		// If no pose value bundle is set the source is discarded, otherwise ownership moves into the stored pose.
		FPoseValueBundleCoWRef Input = Evaluator.GetEvaluationStack().Pop();

		if (PoseValueBundlePtr)
		{
			*PoseValueBundlePtr = Input.Get();
		}
		else
		{
			UE_LOGF(LogAnimation, Error, "Tried to store a pose but there was no target pose value bundle set, the pose will be popped but not stored.");
		}
	}

	void FUAFStorePoseAnimOp::SetPoseValueBundlePtr(const FPoseValueBundlePtr& InPoseValueBundlePtr)
	{
		PoseValueBundlePtr = InPoseValueBundlePtr;
	}
}
