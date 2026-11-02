// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"

namespace UE::ToolsetRegistry
{
	/// Register for tracking of tool call exceptions for the lifetime of this object.
	///
	/// This is FScopedScriptExceptionCapture under the names used by tool call code. Code that
	/// doesn't otherwise depend on the toolset registry (e.g. tests of a subsystem) can use
	/// FScopedScriptExceptionCapture directly.
	class FToolCallExceptionHandler : public FScopedScriptExceptionCapture
	{
	public:
		/// Description of script exceptions raised by UKismetSystemLibrary::RaiseScriptError or
		/// FBlueprintCoreDelegates::ThrowScriptException via
		/// FBlueprintCoreDelegates::OnScriptException during the lifetime of this object.
		FString GetException() const
		{
			return GetCapturedMessage();
		}

		/// Call a function within a scope where it's possible to call
		/// UKismetSystemLibrary::RaiseScriptError() without dynamically calling a UFunction.
		///
		/// When tools are executed via FBlueprintLibraryToolset, a stack frame is configured and
		/// the appropriate method of a class derived from UToolsetDefinition is called.
		/// In test cases it is convenient to be able to call a toolset method directly from C++
		/// but this does not result in the configuration of a Blueprints stack frame (FFrame)
		/// which results in UKismetSystemLibrary::RaiseScriptError() silently doing nothing.
		///
		/// This method calls the specified function within a scope that has a stack frame
		/// constructed on the calling thread such that calls to
		/// UKismetSystemLibrary::RaiseScriptError() within Func will notify this class of the
		/// errors.
		///
		/// @warning This is intended to be only used for testing tools derived from
		/// UToolsetDefinition.
		///
		/// @param Func Function to call within a test scope.
		///
		void CaptureErrorsIn(TFunction<void()>&& Func)
		{
			CallWithinScriptContext(MoveTemp(Func));
		}
	};
}
