// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNextExecuteContext.h"
#include "GameFramework/Actor.h"

void FAnimNextExecuteContext::Log(const FRigVMLogSettings& InLogSettings, const FString& InMessage) const
{
	if (RuntimeSettings.LogFunction.IsValid())
	{
		(*RuntimeSettings.LogFunction)(InLogSettings, this, InMessage);
	}
	else
	{
		if (InLogSettings.Severity == EMessageSeverity::Error)
		{
			UE_LOGFMT(LogAnimation, Error, "{FunctionName}: {Message} [Actor: {ActorPath}]", GetFunctionName(), InMessage, FSoftObjectPath(GetOwningActor()));
		}
		else if (InLogSettings.Severity == EMessageSeverity::Warning)
		{
			UE_LOGFMT(LogAnimation, Warning, "{FunctionName}: {Message} [Actor: {ActorPath}]", GetFunctionName(), InMessage, FSoftObjectPath(GetOwningActor()));
		}
		else
		{
			UE_LOGFMT(LogAnimation, Display, "{FunctionName}: {Message} [Actor: {ActorPath}]", GetFunctionName(), InMessage, FSoftObjectPath(GetOwningActor()));
		}
	}
}
