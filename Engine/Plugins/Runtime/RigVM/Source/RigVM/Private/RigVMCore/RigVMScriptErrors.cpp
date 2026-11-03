// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigVMCore/RigVMScriptErrors.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "UObject/Stack.h"

namespace UE::RigVM
{
	void RaiseScriptErrorOrEnsure(const FString& InMessage)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(InMessage);
		}
		else
		{
			ensureMsgf(false, TEXT("%s"), *InMessage);
		}
	}

	void RaiseScriptErrorOrLog(const FString& InMessage, const FScriptErrorLogCategory& InLogCategory)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(InMessage);
		}
		else
		{
			UE_LOGF_REF(InLogCategory, Error, "%ls", *InMessage);
		}
	}

	void RaiseScriptWarningOrLog(const FString& InMessage, const FScriptErrorLogCategory& InLogCategory)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			FFrame::KismetExecutionMessage(*InMessage, ELogVerbosity::Warning);
		}
		else
		{
			UE_LOGF_REF(InLogCategory, Warning, "%ls", *InMessage);
		}
	}
}
