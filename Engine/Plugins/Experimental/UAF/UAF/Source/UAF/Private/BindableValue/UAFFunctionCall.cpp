// Copyright Epic Games, Inc. All Rights Reserved.

#include "BindableValue/UAFFunctionCall.h"

#include "EngineLogs.h"
#include "Script/UAFScriptComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFFunctionCall)

bool FUAFFunctionCall::Call(FUAFAssetInstance& InArgumentInstance, FUAFScriptComponent& InScriptComponent, TArrayView<UE::UAF::FFunctionArg> InOutputs) const
{
	if (Function.IsNone())
	{
		UE_LOGF(LogAnimation, Warning, "FUAFFunctionCall::Call: no function to call.");
		return false;
	}

	return InScriptComponent.CallFunction(UE::UAF::FFunctionCall::MultiArgumentFunctionCall(Function, {}, InOutputs));
}
