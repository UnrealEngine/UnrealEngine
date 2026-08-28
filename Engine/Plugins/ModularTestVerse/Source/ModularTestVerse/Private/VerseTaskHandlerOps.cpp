// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTaskHandlerOps.h"

#include "E2E/MTFOpMacros.h"
#include "VerseString.h"
#include "VerseTaskHandler.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTaskHandlerOps)

MTF_DEFINE_SERVER_OPERATION(UMTFVerseTaskHandlerOps, bool, StartVerseTaskOnActor, const FActorHandle&, Handle, FName, TaskName)

#if WITH_AUTOMATION_WORKER

bool UMTFVerseTaskHandlerOps::StartVerseTaskOnActor_Impl(const FActorHandle& Handle, FName TaskName)
{
	UWorld* World = GetHandlerWorld();
	if (World == nullptr)
	{
		return false;
	}

	AActor* Actor = Handle.Resolve<AActor>(World);
	if (Actor == nullptr)
	{
		return false;
	}

	const FMTFObjectHandle ObjectHandle = FMTFObjectHandle::FromObject(Actor, Handle.RoleMask);
	return StartVerseTask(ObjectHandle, TaskName);
}

#endif // WITH_AUTOMATION_WORKER

bool UMTFVerseTaskHandlerOps::DispatchStart(UObject* Component, FName TaskName, FVerseTask& OutTask)
{
	verse::verse_task_handler* Handler = Cast<verse::verse_task_handler>(Component);
	if (Handler == nullptr)
	{
		return false;
	}

	const verse::FExecutionContext Context = verse::FExecutionContext::GetActiveContext();
	OutTask = Handler->RunNamedTask(Context, FStringToVerseString(TaskName.ToString()));
	return true;
}
