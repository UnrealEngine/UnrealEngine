// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterMessageInterceptionSubsystem.h"

#include "DisplayClusterMessageInterceptionModule.h"
#include "DisplayClusterScriptErrors.h"

namespace UE::DisplayCluster::MessageInterception::Private
{
	/** The module if this process runs a cluster session; raises and returns null otherwise */
	IDisplayClusterMessageInterceptionModule* GetClusterModuleOrRaise(const TCHAR* FunctionName)
	{
		IDisplayClusterMessageInterceptionModule* Module = IDisplayClusterMessageInterceptionModule::Get();
		if (Module == nullptr || !Module->IsInClusterSession())
		{
			UE::DisplayCluster::Script::RaiseError(FString::Printf(
				TEXT("%s: MessageBus sync exists only in an nDisplay cluster session (a -game render node), not in this process"), FunctionName));
			return nullptr;
		}

		return Module;
	}
}

bool UDisplayClusterMessageInterceptionSubsystem::IsMessageBusInterceptionActive()
{
	const IDisplayClusterMessageInterceptionModule* Module = IDisplayClusterMessageInterceptionModule::Get();
	return Module != nullptr && Module->IsInterceptionActive();
}

int32 UDisplayClusterMessageInterceptionSubsystem::GetQueuedMessageBusMessageCount()
{
	const IDisplayClusterMessageInterceptionModule* Module = IDisplayClusterMessageInterceptionModule::Get();
	return Module != nullptr ? Module->GetQueuedMessageCount() : 0;
}

void UDisplayClusterMessageInterceptionSubsystem::StartMessageBusSync()
{
	if (IDisplayClusterMessageInterceptionModule* Module = UE::DisplayCluster::MessageInterception::Private::GetClusterModuleOrRaise(TEXT("StartMessageBusSync")))
	{
		Module->StartInterception();
	}
}

void UDisplayClusterMessageInterceptionSubsystem::StopMessageBusSync()
{
	if (IDisplayClusterMessageInterceptionModule* Module = UE::DisplayCluster::MessageInterception::Private::GetClusterModuleOrRaise(TEXT("StopMessageBusSync")))
	{
		Module->StopInterception();
	}
}
