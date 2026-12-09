// Copyright Epic Games, Inc. All Rights Reserved.

#include "RL5ScriptResult.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RL5ScriptResult)

void URL5EvaluationResult::Complete(FRL5EvaluationValue&& InValue)
{
	if (InValue.Result.Status != EDNA3ScriptStatus::Ok)
	{
		UE::DNA3Module::CompleteRefused(*this, Value, MoveTemp(InValue), InValue.Result);
		return;
	}
	check(IsInGameThread());
	MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
}
