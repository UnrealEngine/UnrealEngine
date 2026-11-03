// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAnimMixerScriptingErrors.h"

#include "Kismet/KismetSystemLibrary.h"
#include "UObject/Stack.h"

namespace UE::MovieSceneAnimMixerScripting::Private
{
	void RaiseScriptError(const FString& Message)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(Message);
		}
		else
		{
			FFrame::KismetExecutionMessage(*Message, ELogVerbosity::Error);
		}
	}
}
