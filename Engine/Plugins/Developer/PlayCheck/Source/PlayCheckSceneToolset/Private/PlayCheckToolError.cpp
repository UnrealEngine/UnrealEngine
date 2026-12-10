// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckToolError.h"
#include "Blueprint/BlueprintExceptionInfo.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"

DEFINE_LOG_CATEGORY_STATIC(LogPlayCheckSceneToolset, Log, All);

namespace UE::PlayCheckSceneToolset
{
	void RaiseToolError(const FString& Message)
	{
		FFrame* const Stack = FFrame::GetThreadLocalTopStackFrame();
		if (Stack == nullptr)
		{
			UE_LOGF(LogPlayCheckSceneToolset, Warning, "tool error with no script frame to raise it on, so the caller only sees its default return value: %ls", *Message);
			return;
		}
		UE_LOGF(LogPlayCheckSceneToolset, Log, "tool error: %ls", *Message);
		const FBlueprintExceptionInfo Exception(EBlueprintExceptionType::UserRaisedError, FText::FromString(Message));
		FBlueprintCoreDelegates::ThrowScriptException(Stack->Object, *Stack, Exception);
	}
}
