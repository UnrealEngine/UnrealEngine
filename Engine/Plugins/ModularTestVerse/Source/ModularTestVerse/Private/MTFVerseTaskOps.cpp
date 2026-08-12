// Copyright Epic Games, Inc. All Rights Reserved.

#include "MTFVerseTaskOps.h"

#include "AutoRTFM.h"
#include "E2E/MTFOpMacros.h"
#include "VerseContentScope.h"
#include "VerseTask.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFVerseTaskOps)

MTF_DEFINE_SERVER_OPERATION(UMTFVerseTaskOps, bool, StartVerseTask, const FMTFObjectHandle&, Component, FName, TaskName)

MTF_DEFINE_SERVER_OPERATION(UMTFVerseTaskOps, bool, IsVerseTaskComplete)

MTF_DEFINE_SERVER_OPERATION(UMTFVerseTaskOps, FMTFVerseTaskResult, GetVerseTaskResult)

void UMTFVerseTaskOps::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UMTFVerseTaskOps* This = CastChecked<UMTFVerseTaskOps>(InThis);
	This->CurrentTask.AddReferencedObjects(Collector);
	Super::AddReferencedObjects(InThis, Collector);
}

#if WITH_AUTOMATION_WORKER

bool UMTFVerseTaskOps::StartVerseTask_Impl(const FMTFObjectHandle& Component, FName TaskName)
{
	UObject* ResolvedComponent = ResolveObjectInWorld<UObject>(Component);
	if (ResolvedComponent == nullptr)
	{
		return false;
	}

	verse::FTransientContentScopeGuard ScopeGuard(ResolvedComponent);

	FVerseTask NewTask;
	if (!DispatchStart(ResolvedComponent, TaskName, NewTask))
	{
		return false;
	}

	AutoRTFM::Transact([this, &NewTask, &TaskName]
	{
		CurrentTask = NewTask;
		CurrentTaskName = TaskName;
		bTaskStarted = true;
	});
	return true;
}

bool UMTFVerseTaskOps::IsVerseTaskComplete_Impl()
{
	if (!bTaskStarted)
	{
		return false;
	}

	return !CurrentTask || CurrentTask.Completed().IsSet();
}

FMTFVerseTaskResult UMTFVerseTaskOps::GetVerseTaskResult_Impl()
{
	if (!bTaskStarted || !CurrentTask)
	{
		return FMTFVerseTaskResult{};
	}

	return MarshalResult(CurrentTask, CurrentTaskName);
}

#endif // WITH_AUTOMATION_WORKER

bool UMTFVerseTaskOps::DispatchStart(UObject* /*Component*/, FName /*TaskName*/, FVerseTask& /*OutTask*/)
{
	return false;
}

FMTFVerseTaskResult UMTFVerseTaskOps::MarshalResult(const FVerseTask& /*Task*/, FName /*TaskName*/)
{
	return FMTFVerseTaskResult{};
}
