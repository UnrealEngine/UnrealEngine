// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOpCore/UAFAnimOpArrayView.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

namespace UE::UAF
{
	void FUAFAnimOpArrayView::GetAnimOps(TAdderRef<const FUAFAnimOp*> OutAnimOps) const
	{
		for (const FUAFAnimOp* AnimOp : AnimOps)
		{
			// We allow null entries in an array view but they are unlikely and best avoided when possible
			if (AnimOp == nullptr) [[unlikely]]
			{
				continue;
			}

			OutAnimOps.Add(AnimOp);
		}
	}

	void FUAFAnimOpArrayView::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		TUAFStack<FPoseValueBundleCoWRef>& EvaluationStack = Evaluator.GetEvaluationStack();

		for (FUAFAnimOp* AnimOp : AnimOps)
		{
			// We allow null entries in an array view but they are unlikely and best avoided when possible
			if (AnimOp == nullptr) [[unlikely]]
			{
				continue;
			}

			if (EvaluationStack.Num() < AnimOp->GetNumInputs()) [[unlikely]]
			{
				UE_LOGF(LogAnimation, Warning, "Too few inputs provided, AnimOp will be skipped.");
				continue;
			}

			AnimOp->EvaluateValues(Evaluator);
		}
	}

	void FUAFAnimOpArrayView::EvaluateNotifies(FUAFAnimOpNotifyEvaluator& Evaluator)
	{
		for (FUAFAnimOp* AnimOp : AnimOps)
		{
			// We allow null entries in an array view but they are unlikely and best avoided when possible
			if (AnimOp == nullptr) [[unlikely]]
			{
				continue;
			}

			if (!AnimOp->HasEvaluateNotifies()) [[likely]]
			{
				// We skip AnimOps that don't implement EvaluateNotifies since most of them don't
				continue;
			}

			AnimOp->EvaluateNotifies(Evaluator);
		}
	}

	void FUAFAnimOpArrayView::EvaluateSynchronization(FUAFAnimOpSyncEvaluator& Evaluator)
	{
		for (FUAFAnimOp* AnimOp : AnimOps)
		{
			// We allow null entries in an array view but they are unlikely and best avoided when possible
			if (AnimOp == nullptr) [[unlikely]]
			{
				continue;
			}

			AnimOp->EvaluateSynchronization(Evaluator);
		}
	}
}
