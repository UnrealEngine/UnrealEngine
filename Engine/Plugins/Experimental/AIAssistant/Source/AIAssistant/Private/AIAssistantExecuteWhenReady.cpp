// Copyright Epic Games, Inc. All Rights Reserved.


#include "AIAssistantExecuteWhenReady.h"


void UE::AIAssistant::FExecuteWhenReady::Enqueue(FDeferredExecutionFunction&& DeferredExecutionFunction)
{
	if (GetReadyState() == EReadyState::Execute)
	{
		DeferredExecutionFunction();
	}
	else 
	{
		DeferredExecutionFunctions.Add(MoveTemp(DeferredExecutionFunction));
	}
}


void UE::AIAssistant::FExecuteWhenReady::Update()
{
	if (GetReadyState() == EReadyState::Execute)
	{
		for (TArray<FDeferredExecutionFunction> Functions = MoveTemp(DeferredExecutionFunctions);
			FDeferredExecutionFunction& Function : Functions)
		{
			Function();
		}
	}
	else if (GetReadyState() == EReadyState::Reject)
	{
		Reset();
	}
}


void UE::AIAssistant::FExecuteWhenReady::Reset()
{
	DeferredExecutionFunctions.Empty();
}


TArray<UE::AIAssistant::FExecuteWhenReady::FDeferredExecutionFunction>& UE::AIAssistant::FExecuteWhenReady::GetDeferredExecutionFunctions()
{
	return DeferredExecutionFunctions;
}
