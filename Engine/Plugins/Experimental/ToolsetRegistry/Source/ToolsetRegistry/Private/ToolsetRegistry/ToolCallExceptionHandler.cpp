// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolCallExceptionHandler.h"

#include "Blueprint/BlueprintExceptionInfo.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Stack.h"

#include "ToolsetRegistry/DelegateHandle.h"
#include "ToolsetRegistry/ToolCallExceptionHandlerInternal.h"

namespace UE::ToolsetRegistry
{
	FToolCallExceptionHandler::FToolCallExceptionHandler()
		: ScriptExceptionHandle(
			FDelegateHandleRaii::Create(
				FBlueprintCoreDelegates::OnScriptException,
				FBlueprintCoreDelegates::OnScriptException.AddRaw(
					this, &FToolCallExceptionHandler::OnScriptException)))
	{
		ScriptExceptionClaim.Emplace();
	}

	void FToolCallExceptionHandler::OnScriptException(
			const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info)
	{
		TOptional<FString> ErrorMessage = GetBlueprintExceptionMessage(Info, StackFrame);
		if (ErrorMessage.IsSet())
		{
			AddToExceptionMessage(ErrorMessage.GetValue());
		}
	}

	namespace
	{
		FString FormatFrame(const UObject* Object, const UStruct* Node)
		{
			return Object && Node
				? FString::Printf(TEXT("%s.%s"), *Object->GetName(), *Node->GetName())
				: FString();
		}

		// The native entry point the script call came in through, which for a tool call is the tool
		// UFunction itself. Empty when the frame has no tracking parent.
		FString FormatEntryFrame(const FFrame& StackFrame)
		{
			return StackFrame.PreviousTrackingFrame
				? FormatFrame(StackFrame.PreviousTrackingFrame->Object,
					StackFrame.PreviousTrackingFrame->Node)
				: FString();
		}

		// The frame that was executing when the exception was thrown, e.g. the Blueprint function
		// whose graph faulted. This is what locates a fault the tool did not author.
		FString FormatThrowingFrame(const FFrame& StackFrame)
		{
			return FormatFrame(StackFrame.Object, StackFrame.Node);
		}
	}

	FString FToolCallExceptionHandler::GetBackupExceptionMessage(
		const FString& ExceptionTypeName, const FFrame& StackFrame)
	{
		// Generate as useful a message as we can if the exception didn't provide one. With nothing but
		// a type name to report, naming the tool that produced it is the most useful thing there is,
		// so the entry frame wins here.
		FString FrameContext = FormatEntryFrame(StackFrame);
		if (FrameContext.IsEmpty())
		{
			FrameContext = FormatThrowingFrame(StackFrame);
		}
		return FrameContext.IsEmpty()
			? ExceptionTypeName
			: FString::Printf(TEXT("%s in %s"), *ExceptionTypeName, *FrameContext);
	}

	TOptional<FString> FToolCallExceptionHandler::GetBlueprintExceptionMessage(
		const FBlueprintExceptionInfo& Info, const FFrame& StackFrame)
	{
		EBlueprintExceptionType::Type ExceptionType = Info.GetType();

		const FText& Description = Info.GetDescription();
		if (!Description.IsEmpty())
		{
			// A tool raising its own error already names what failed, and the caller knows which
			// tool it invoked, so naming the frame there is noise. The handler also captures
			// exceptions thrown by the VM anywhere under the call - a runtime Accessed None from a
			// construction script re-run during a Blueprint compile, say - and those arrive with no
			// indication of where they came from, which is what the frame supplies.
			// The throwing frame, not the entry frame: the caller already knows which tool it invoked,
			// so naming that adds nothing. What it cannot see is the Blueprint function that faulted.
			const FString FrameContext = ExceptionType == EBlueprintExceptionType::UserRaisedError
				? FString()
				: FormatThrowingFrame(StackFrame);
			return FrameContext.IsEmpty()
				? Description.ToString()
				: FString::Printf(TEXT("%s (in %s)"), *Description.ToString(), *FrameContext);
		}

		const FString* ErrorString =
			UE::ToolsetRegistry::Internal::HandledBlueprintExceptionTypeToErrorStrings.Find(
				ExceptionType);
		if (ErrorString) return GetBackupExceptionMessage(*ErrorString, StackFrame);

		checkfSlow(
			UE::ToolsetRegistry::Internal::IgnoredBlueprintExceptionTypes.Contains(ExceptionType),
			TEXT("Unhandled exception type %d"), ExceptionType);
		return TOptional<FString>();
	}

	void FToolCallExceptionHandler::AddToExceptionMessage(const FString& NewMessage)
	{
		if (NewMessage.IsEmpty())
		{
			return;
		}
		else if (ScriptException.IsEmpty())
		{
			ScriptException = NewMessage;
		}
		else
		{
			ScriptException += FString::Printf(TEXT("\n%s"), *NewMessage);
		}
	}

	void FToolCallExceptionHandler::CaptureErrorsIn(TFunction<void()>&& Func)
	{
		UE::ToolsetRegistry::Internal::CallWithinBlueprintScript(MoveTemp(Func));
	}

	void FToolCallExceptionHandler::StopCapturing()
	{
		ScriptExceptionHandle.Reset();
		ScriptExceptionClaim.Reset();
	}
}

