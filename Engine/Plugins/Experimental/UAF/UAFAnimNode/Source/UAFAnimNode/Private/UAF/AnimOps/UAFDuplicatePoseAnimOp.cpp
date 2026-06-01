// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFDuplicatePoseAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

namespace UE::UAF
{
	FUAFDuplicatePoseAnimOp::FUAFDuplicatePoseAnimOp()
	: FUAFAnimOp(1,2)
	{
		InitializeAs<FUAFDuplicatePoseAnimOp>();
	}

	void FUAFDuplicatePoseAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		if (const FPoseValueBundleCoWRef* Top = Evaluator.GetEvaluationStack().Peek())
		{
			Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef(*Top));
		}
	}
}
