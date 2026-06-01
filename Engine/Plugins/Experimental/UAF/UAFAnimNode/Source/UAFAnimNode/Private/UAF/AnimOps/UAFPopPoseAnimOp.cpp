// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFPopPoseAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

namespace UE::UAF
{
	FUAFPopPoseAnimOp::FUAFPopPoseAnimOp()
	: FUAFAnimOp(1,0)
	{
		InitializeAs<FUAFPopPoseAnimOp>();
	}

	void FUAFPopPoseAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		(void)Evaluator.GetEvaluationStack().Pop();
	}
}
