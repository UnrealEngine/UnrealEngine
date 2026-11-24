// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterScriptErrors.h"

#include "DisplayClusterConfigurationLog.h"
#include "Kismet/KismetSystemLibrary.h"
#include "UObject/Stack.h"

namespace UE::DisplayCluster::Script
{
	void RaiseError(const FString& Message)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(Message);
			return;
		}

		// RaiseScriptError cannot report errors from native callers.
		UE_LOGF(LogDisplayClusterConfiguration, Error, "%ls", *Message);
	}
}
