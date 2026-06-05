// Copyright Epic Games, Inc. All Rights Reserved.

#include "EvaluationVM/Tasks/ApplyNamedSetTask.h"

#include "EvaluationVM/EvaluationVM.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ApplyNamedSetTask)

namespace UE::UAF
{
	FPushNamedSetTask FPushNamedSetTask::Make(FName SetName)
	{
		FPushNamedSetTask Task;
		Task.SetName = SetName;
		return Task;
	}

	void FPushNamedSetTask::Execute(UE::UAF::FEvaluationVM& VM) const
	{
		// If we use the old runtime, do nothing
	}

	FPopNamedSetTask FPopNamedSetTask::Make(FName ExpectedSetName)
	{
		FPopNamedSetTask Task;
		Task.ExpectedSetName = ExpectedSetName;
		return Task;
	}

	void FPopNamedSetTask::Execute(UE::UAF::FEvaluationVM& VM) const
	{
		// If we use the old runtime, do nothing
	}
}
