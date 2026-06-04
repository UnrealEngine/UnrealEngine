// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFLoadPoseAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

namespace UE::UAF
{
	FUAFLoadPoseAnimOp::FUAFLoadPoseAnimOp()
	: FUAFAnimOp(0, 1)
	{
		InitializeAs<FUAFLoadPoseAnimOp>();
	}

	void FUAFLoadPoseAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		// Empty bundles should never be Immutable so only push Immutable pose if we are non-empty
		if (PoseValueBundlePtr && !PoseValueBundlePtr->IsEmpty())
		{
			Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeImmutable(PoseValueBundlePtr.Get()));
		}
		else
		{
			const FUAFAnimOpValueEvaluationContext& AnimOpEvaluationContext = Evaluator.GetActiveEvaluationContext();
			FPoseValueBundleStack EmptyBundle(AnimOpEvaluationContext.GetNamedSet());
			Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(EmptyBundle)));
		}
	}

	void FUAFLoadPoseAnimOp::SetPoseValueBundlePtr(const FPoseValueBundlePtr& InPoseValueBundlePtr)
	{
		PoseValueBundlePtr = InPoseValueBundlePtr;
	}
}
