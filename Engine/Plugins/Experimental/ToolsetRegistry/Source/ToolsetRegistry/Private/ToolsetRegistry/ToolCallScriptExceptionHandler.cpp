// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolCallScriptExceptionHandler.h"

#include "Blueprint/BlueprintExceptionInfo.h"
#include "UObject/Stack.h"

#include "ToolsetRegistry/DelegateHandle.h"
#include "ToolsetRegistry/Module.h"

namespace UE::ToolsetRegistry::Internal
{

	FToolCallScriptExceptionHandler::FToolCallScriptExceptionHandler()
		: ScriptExceptionHandle(
			FDelegateHandleRaii::Create(
				FBlueprintCoreDelegates::OnScriptException,
				FBlueprintCoreDelegates::OnScriptException.AddRaw(
					this, &FToolCallScriptExceptionHandler::OnScriptException))),
		  RuntimeScriptExceptionHandle(
			  [this](ELogVerbosity::Type Verbosity, const TCHAR* ExceptionMessage, const TCHAR* StackMessage)
			  {
				  AddToExceptionMessage(FString(ExceptionMessage));

				  // Also log to console to make more obvious to tool developers.
				  UE_LOG(LogToolsetRegistry, Warning, TEXT("Error running tool:\n%s"), ExceptionMessage);
			  })
	{}

	void FToolCallScriptExceptionHandler::OnScriptException(
			const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info)
	{
		TOptional<FString> ErrorMessage = GetBlueprintExceptionMessage(Info, StackFrame);
		if (ErrorMessage.IsSet())
		{
			AddToExceptionMessage(ErrorMessage.GetValue());
		}
	}

	FString FToolCallScriptExceptionHandler::GetBackupExceptionMessage(
		const FString& ExceptionType, const FFrame& StackFrame)
	{
		// Generate as useful a message as we can if the exception didn't provide one.
		FString FallbackExceptionMessage;
		if (StackFrame.PreviousTrackingFrame &&
			StackFrame.PreviousTrackingFrame->Object &&
			StackFrame.PreviousTrackingFrame->Node)
		{
			FallbackExceptionMessage = FString::Printf(
				TEXT("%s in %s.%s"), *ExceptionType,
				*StackFrame.PreviousTrackingFrame->Object->GetName(),
				*StackFrame.PreviousTrackingFrame->Node->GetName());
		}
		else if (StackFrame.Object && StackFrame.Node)
		{
			FallbackExceptionMessage = FString::Printf(
				TEXT("%s in %s.%s"), *ExceptionType,
				*StackFrame.Object->GetName(),
				*StackFrame.Node->GetName());
		}
		else
		{
			FallbackExceptionMessage = ExceptionType;
		}
		return FallbackExceptionMessage;
	}

	TOptional<FString> FToolCallScriptExceptionHandler::GetBlueprintExceptionMessage(
		const FBlueprintExceptionInfo& Info, const FFrame& StackFrame)
	{
		TOptional<FString> ExceptionMessage;
		switch (Info.GetType())
		{
			// Ignore breakpoints & tracepoints.
			case EBlueprintExceptionType::Breakpoint:
				// Ignore and fall through
			case EBlueprintExceptionType::Tracepoint:
				// Ignore and fall through
			case EBlueprintExceptionType::WireTracepoint:
				// Return unset message, to be ignored.
				break;
			case EBlueprintExceptionType::AccessViolation:
				ExceptionMessage = Info.GetDescription().IsEmpty() ?
					GetBackupExceptionMessage(TEXT("AccessViolation"), StackFrame) :
					Info.GetDescription().ToString();
				break;
			case EBlueprintExceptionType::InfiniteLoop:
				ExceptionMessage = Info.GetDescription().IsEmpty() ?
					GetBackupExceptionMessage(TEXT("InfiniteLoop"), StackFrame) :
					Info.GetDescription().ToString();
				break;
			case EBlueprintExceptionType::NonFatalError:
				ExceptionMessage = Info.GetDescription().IsEmpty() ?
					GetBackupExceptionMessage(TEXT("NonFatalError"), StackFrame) :
					Info.GetDescription().ToString();
				break;
			case EBlueprintExceptionType::FatalError:
				ExceptionMessage = Info.GetDescription().IsEmpty() ?
					GetBackupExceptionMessage(TEXT("FatalError"), StackFrame) :
					Info.GetDescription().ToString();
				break;
			case EBlueprintExceptionType::AbortExecution:
				ExceptionMessage = Info.GetDescription().IsEmpty() ?
					GetBackupExceptionMessage(TEXT("AbortExecution"), StackFrame) :
					Info.GetDescription().ToString();
				break;
			case EBlueprintExceptionType::UserRaisedError:
				ExceptionMessage = Info.GetDescription().IsEmpty() ?
					GetBackupExceptionMessage(TEXT("UserRaisedError"), StackFrame) :
					Info.GetDescription().ToString();
				break;
			default:
				checkNoEntry();
				break;
		}
		return ExceptionMessage;
	}

	void FToolCallScriptExceptionHandler::AddToExceptionMessage(const FString& NewMessage)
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
}

