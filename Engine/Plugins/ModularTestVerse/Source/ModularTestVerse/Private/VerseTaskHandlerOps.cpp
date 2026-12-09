// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	CurrentHandler = Handler;
	Handler->ResetFailures();

	const verse::FExecutionContext Context = verse::FExecutionContext::GetActiveContext();
	OutTask = Handler->RunNamedTask(Context, FStringToVerseString(TaskName.ToString()));
	return true;
}

FMTFVerseTaskResult UMTFVerseTaskHandlerOps::MarshalResult(const FVerseTask& Task, FName TaskName)
{
	FMTFVerseTaskResult Result;
	// GetResult isn't const-qualified, but the object behind Task (the base class's own CurrentTask member) isn't const either.
	Result.bSuccess = const_cast<FVerseTask&>(Task).GetResult<bool>();

	if (verse::verse_task_handler* Handler = CurrentHandler.Get())
	{
		const TArray<FString>& Failures = Handler->GetFailures();
		if (!Failures.IsEmpty())
		{
			Result.bSuccess = false;
			Result.Message = FString::Join(Failures, TEXT("; "));
		}
	}

	return Result;
}
