// Copyright Epic Games, Inc. All Rights Reserved.

// Must include its own header first
#include "SolarisCoroutineLibrary.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMVerseClass.h"
#include "Internationalization/Text.h"
#include "AutoRTFM.h"
#include "Templates/UnrealTemplate.h"

#if WITH_VERSE_BPVM
#include "VerseTask.h"
#include "VerseTaskGroup.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SolarisCoroutineLibrary)

UObject* USolarisCoroutineLibrary::TaskMake(UClass* Type, UObject* Caller, int64 CallerResumeState, int64 CallerCancelState)
{
	UObject* Result = nullptr;

#if WITH_VERSE_BPVM
	const TSharedRef<verse::FContentScope>& ContentScope = verse::FContentScopeGuard::GetActiveScope();

	if (ContentScope->ShouldExecuteCodeWithThisScope())
	{
		if (verse::task_group* TaskGroup = ContentScope->GetTaskGroup(); ensure(TaskGroup))
		{
			Result = TaskGroup->TaskMake(
				ContentScope,
				Type,
				Caller ? CastChecked<verse::task>(Caller) : nullptr,
				IntCastChecked<int32>(CallerResumeState),
				IntCastChecked<int32>(CallerCancelState));

			// TaskMake should only return null if it's raised a runtime exception.
			ensure(Result || !ContentScope->ShouldExecuteCodeWithThisScope());
		}
	}
#endif // WITH_VERSE_BPVM

	return Result;
}

void USolarisCoroutineLibrary::TaskComplete(UObject* InTask)
{
#if WITH_VERSE_BPVM
	if (InTask)
	{
		verse::task* Task = CastChecked<verse::task>(InTask);
		Task->PhaseToComplete();
		Task->CancelSubtasks();
		Task->Free();
	}
#endif // WITH_VERSE_BPVM
}

void USolarisCoroutineLibrary::TaskCancel(UObject* Task)
{
#if WITH_VERSE_BPVM
	if (Task)
	{
		CastChecked<verse::task>(Task)->Cancel();
	}
#endif // WITH_VERSE_BPVM
}

int64 USolarisCoroutineLibrary::TaskGetState(UObject* Task)
{
#if WITH_VERSE_BPVM
	return CastChecked<verse::task>(Task)->_State;
#else
	return 0;
#endif // WITH_VERSE_BPVM
}

DEFINE_FUNCTION(USolarisCoroutineLibrary::execTaskGetReturnProperty)
{
#if WITH_VERSE_BPVM
	P_GET_OBJECT(verse::task, Task);
	P_FINISH;

	FProperty* ReturnProperty = (FProperty*)((UFunction*)Task->GetClass())->GetReturnProperty();
	Stack.MostRecentProperty = ReturnProperty;

	if (ReturnProperty == nullptr || !Task->IsA((UClass*)ReturnProperty->InternalGetOwnerAsUObjectUnsafe()))
	{
#define LOCTEXT_NAMESPACE "ScriptCore"
		FBlueprintExceptionInfo ExceptionInfo(EBlueprintExceptionType::AbortExecution, FText::Format(LOCTEXT("MissingProperty", "Attempted to access missing property '{0}'. If this is a packaged/cooked build, are you attempting to use an editor-only property?"), FText::FromString(GetNameSafe(ReturnProperty))));
		FBlueprintCoreDelegates::ThrowScriptException(Task, Stack, ExceptionInfo);
#undef LOCTEXT_NAMESPACE

		Stack.MostRecentPropertyAddress = nullptr;
		Stack.MostRecentPropertyContainer = nullptr;
	}
	else
	{
		Stack.MostRecentPropertyAddress = ReturnProperty->ContainerPtrToValuePtr<uint8>(Task);
		Stack.MostRecentPropertyContainer = (uint8*)Task;

		if (RESULT_PARAM)
		{
			ReturnProperty->CopyCompleteValueToScriptVM(RESULT_PARAM, Stack.MostRecentPropertyAddress);
		}
	}
#endif // WITH_VERSE_BPVM
}

