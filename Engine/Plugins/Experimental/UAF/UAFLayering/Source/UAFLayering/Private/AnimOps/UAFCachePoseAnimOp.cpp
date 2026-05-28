// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimOps/UAFCachePoseAnimOp.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

namespace UE::UAF::Layering
{
	FUAFCachePoseAnimOp::FUAFCachePoseAnimOp()
		: FUAFAnimOp(1, 0)
	{
		InitializeAs<FUAFCachePoseAnimOp>();
	}
	
	void FUAFCachePoseAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		FPoseValueBundleCoWRef Input = Evaluator.GetEvaluationStack().Pop();
		
		// Todo: Do the actual caching of the value bundle
	}
}

