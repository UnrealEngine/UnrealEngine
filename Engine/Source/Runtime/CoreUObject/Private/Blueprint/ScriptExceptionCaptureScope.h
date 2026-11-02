// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/Function.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "ScriptExceptionCaptureScope.generated.h"

// Supplies the script stack frame for FScopedScriptExceptionCapture::CallWithinScriptContext.
UCLASS(Transient, HideDropdown)
class UScriptExceptionCaptureScope : public UObject
{
	GENERATED_BODY()

public:
	// Calls Func through ProcessEvent.
	void CallFunction(TFunction<void()>&& Func);

protected:
	UFUNCTION()
	void CallFunctionInternal();

private:
	TFunction<void()> FunctionToCall;
};
