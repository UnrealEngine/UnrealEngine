// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Blueprint/BlueprintExceptionInfo.h"
#include "UObject/Stack.h"

#include "ToolsetRegistry/DelegateHandle.h"

namespace UE::ToolsetRegistry::Internal
{
	// Register for tracking of script exceptions for the lifetime of this object.
	class FToolCallScriptExceptionHandler
	{
	  public:
		FToolCallScriptExceptionHandler();

		~FToolCallScriptExceptionHandler() = default;

		// Track script exceptions raised by UKismetSystemLibrary::RaiseScriptError or
		// FBlueprintCoreDelegates::ThrowScriptException via FBlueprintCoreDelegates::OnScriptException
		// and copy into local storage.
		void OnScriptException(
			const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info);

		FString GetException() const
		{
			return ScriptException;
		}

	  private:
		FString GetBackupExceptionMessage(const FString& ExceptionType, const FFrame& StackFrame);

		TOptional<FString> GetBlueprintExceptionMessage(const FBlueprintExceptionInfo& Info, const FFrame& StackFrame);

		void AddToExceptionMessage(const FString& NewMessage);

		// Handler for FBlueprintCoreDelegates::OnScriptException
		FDelegateHandleRaii ScriptExceptionHandle;
		// Handler for FScriptExceptionHandler
		FScopedScriptExceptionHandler RuntimeScriptExceptionHandle;
		// Raised script exception message.
		FString ScriptException;
	};
}
