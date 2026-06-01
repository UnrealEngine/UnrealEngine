// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFSwapPoseAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

namespace UE::UAF
{
	FUAFSwapPoseAnimOp::FUAFSwapPoseAnimOp()
	: FUAFAnimOp(2,2)
	{
		InitializeAs<FUAFSwapPoseAnimOp>();
	}

	void FUAFSwapPoseAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		TUAFStack<FPoseValueBundleCoWRef>& Stack = Evaluator.GetEvaluationStack();
		FPoseValueBundleCoWRef Top = Stack.Pop();
		FPoseValueBundleCoWRef Below = Stack.Pop();
		Stack.Push(MoveTemp(Top));
		Stack.Push(MoveTemp(Below));
	}
}
