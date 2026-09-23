// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolCallExceptionHandlerInternal.h"

#include "Containers/UnrealString.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/StrongObjectPtr.h"

#include "ToolsetRegistry/ToolCallExceptionHandlerTestScope.h"

namespace UE::ToolsetRegistry::Internal
{
	void CallWithinBlueprintScript(TFunction<void()>&& Func)
	{
		// Func can run arbitrary tool code, including operations (e.g. Blueprint compilation) that
		// trigger a synchronous CollectGarbage() partway through. A bare NewObject<>() result has no
		// referencer the GC can see, so without this strong ref the scope object -- and the
		// FunctionToCall it's actively executing via ProcessEvent -- can be collected out from under
		// itself mid-call.
		TStrongObjectPtr<UToolCallExceptionHandlerTestScope> Scope(NewObject<UToolCallExceptionHandlerTestScope>());
		Scope->CallFunction(MoveTemp(Func));
	}
}