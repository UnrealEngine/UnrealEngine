// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFAppendNotifiesAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpNotifyEvaluator.h"

namespace UE::UAF
{
	FUAFAppendNotifiesAnimOp::FUAFAppendNotifiesAnimOp()
		: FUAFAnimOp(0, 0)
	{
		InitializeAs<FUAFAppendNotifiesAnimOp>();
	}

	void FUAFAppendNotifiesAnimOp::EvaluateNotifies(FUAFAnimOpNotifyEvaluator& Evaluator)
	{
		Evaluator.GetNotifies().Append(Notifies);
	}
}
