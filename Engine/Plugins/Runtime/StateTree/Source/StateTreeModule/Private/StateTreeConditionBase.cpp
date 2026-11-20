// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeConditionBase.h"

#include "StateTreeExecutionContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StateTreeConditionBase)

TConstArrayView<FInstancedStruct> FStateTreeConditionBase::GetOwningTransitionPayloads(const FStateTreeExecutionContext& Context) const
{
	return Context.GetOwningTransitionPayloads();
}
