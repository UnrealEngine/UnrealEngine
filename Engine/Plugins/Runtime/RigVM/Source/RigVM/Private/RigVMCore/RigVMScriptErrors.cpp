// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigVMCore/RigVMScriptErrors.h"
#include "Kismet/KismetSystemLibrary.h"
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
}
