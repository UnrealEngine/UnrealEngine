// Copyright Epic Games, Inc. All Rights Reserved.

#include "Module/ModuleTickFunction.h"

#include "AnimNextDebugDraw.h"
#include "AnimNextStats.h"
#include "RigVMRuntimeDataRegistry.h"
#include "Algo/TopologicalSort.h"
#include "Component/AnimNextWorldSubsystem.h"
#include "Module/AnimNextModule.h"
#include "Module/ModuleTaskContext.h"
#include "Module/ProxyVariablesContext.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "Module/ModuleEvents.h"
#include "TraitCore/TraitEventList.h"
#include "Module/ModuleGuard.h"


namespace UE::AnimNext
{

void FModuleEndTickFunction::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
{
	Run(DeltaTime);
}

void FModuleEndTickFunction::Run(float DeltaTime)
{
	SCOPED_NAMED_EVENT(AnimNext_Module_EndTick, FColor::Orange);

	FModuleWriteGuard Guard(ModuleInstance);

	// Give module a chance to finish up processing
	ModuleInstance->EndExecution(DeltaTime);

	// Decrement the remaining lifetime of the input events we processed and queue up any remaining events
	DecrementLifetimeAndPurgeExpired(ModuleInstance->InputEventList, ModuleInstance->OutputEventList);

	// Filter out our schedule action events, we'll hand them off to the main thread to execute
	FTraitEventList MainThreadActionEventList;
	if (!ModuleInstance->OutputEventList.IsEmpty())
	{
		for (FAnimNextTraitEventPtr& Event : ModuleInstance->OutputEventList)
		{
			if (!Event->IsValid())
			{
				continue;
			}

			if (FAnimNextModule_ActionEvent* ActionEvent = Event->AsType<FAnimNextModule_ActionEvent>())
			{
				if (ActionEvent->IsThreadSafe())
				{
					// Execute this action now
					ActionEvent->Execute();
				}
				else
				{
					// Defer this action and execute it on the main thread
					MainThreadActionEventList.Push(Event);
				}
			}
		}

		// Reset our list of output events, we don't retain any
		ModuleInstance->OutputEventList.Reset();
	}

	if(ModuleInstance->RunState == FAnimNextModuleInstance::ERunState::PendingInitialUpdate)
	{
		if(ModuleInstance->InitMethod == EAnimNextModuleInitMethod::InitializeAndPause
#if WITH_EDITOR
			|| (ModuleInstance->InitMethod == EAnimNextModuleInitMethod::InitializeAndPauseInEditor && ModuleInstance->WorldType == EWorldType::Editor)
#endif
		)
		{
			// Queue task to disable ourselves
			FAnimNextModuleInstance::RunTaskOnGameThread([ModuleHandle = ModuleInstance->Handle, WeakObject = TWeakObjectPtr<UObject>(ModuleInstance->Object)]()
			{
				check(IsInGameThread());
				UAnimNextWorldSubsystem* WorldSubsystem = UAnimNextWorldSubsystem::Get(WeakObject.Get());
				WorldSubsystem->EnableHandle(ModuleHandle, false);
			});
		}
	}

	if (!MainThreadActionEventList.IsEmpty())
	{
		FAnimNextModuleInstance::RunTaskOnGameThread([MainThreadActionEventList = MoveTemp(MainThreadActionEventList)]()
			{
				check(IsInGameThread());
				for (const FAnimNextTraitEventPtr& Event : MainThreadActionEventList)
				{
					FAnimNextModule_ActionEvent* ActionEvent = Event->AsType<FAnimNextModule_ActionEvent>();
					ActionEvent->Execute();
				}
			});
	}

#if UE_ENABLE_DEBUG_DRAWING
	// Perform any debug drawing
	ModuleInstance->DebugDraw->Draw();
#endif
}

FString FModuleEndTickFunction::DiagnosticMessage()
{
	return TEXT("AnimNext: ModuleEnd");
}

void FModuleEventTickFunction::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
{
	Run(DeltaTime);
}

void FModuleEventTickFunction::Run(float InDeltaTime)
{
	SCOPED_NAMED_EVENT(AnimNext_Module_EventTick, FColor::Orange);

	FModuleWriteGuard Guard(ModuleInstance);

	while (!PreExecuteTasks.IsEmpty())
	{
		TOptional<TUniqueFunction<void(const FModuleTaskContext&)>> Function = PreExecuteTasks.Dequeue();
		check(Function.IsSet());
		Function.GetValue()(FModuleTaskContext(*ModuleInstance));
	}

	ModuleInstance->RaiseTraitEvents(ModuleInstance->InputEventList);

	OnPreModuleEvent.Broadcast(FModuleTaskContext(*ModuleInstance));

	ModuleInstance->RunRigVMEvent(EventName, InDeltaTime);

	ModuleInstance->RaiseTraitEvents(ModuleInstance->OutputEventList);

	while (!PostExecuteTasks.IsEmpty())
	{
		TOptional<TUniqueFunction<void(const FModuleTaskContext&)>> Function = PostExecuteTasks.Dequeue();
		check(Function.IsSet());
		Function.GetValue()(FModuleTaskContext(*ModuleInstance));
	}
}

#if WITH_EDITOR

void FModuleEventTickFunction::InitializeAndRunModule(FAnimNextModuleInstance& InModuleInstance)
{
	// Sort tick functions topologically
	TArray<FModuleEventTickFunction*> TickFunctionPtrs;
	TickFunctionPtrs.Reserve(InModuleInstance.TickFunctions.Num());
	Algo::Transform(InModuleInstance.TickFunctions, TickFunctionPtrs, [](const FModuleEventTickFunction& InTickFunction){ return const_cast<FModuleEventTickFunction*>(&InTickFunction); });
	TArray<FModuleEventTickFunction*> DependencyPtrs;
	Algo::TopologicalSort(
		TickFunctionPtrs,
		[&DependencyPtrs, &InModuleInstance](FModuleEventTickFunction* InTickFunction)
		{
			DependencyPtrs.Reset();

			// Add direct prereqs
			for(const FTickPrerequisite& Prerequisite : InTickFunction->GetPrerequisites())
			{
				DependencyPtrs.Add(static_cast<FModuleEventTickFunction*>(Prerequisite.PrerequisiteTickFunction));
			}

			// Also add any tick functions in prior tick groups that we don't already have
			for(FModuleEventTickFunction& TickFunction : InModuleInstance.TickFunctions)
			{
				if(TickFunction.TickGroup < InTickFunction->TickGroup && !DependencyPtrs.Contains(&TickFunction))
				{
					DependencyPtrs.Add(&TickFunction);
				}
			}

			return DependencyPtrs;
		},
		Algo::ETopologicalSort::None);

	// Run sorted tick functions
	for(FModuleEventTickFunction* TickFunction : TickFunctionPtrs)
	{
		TickFunction->Run(0.0f);
	}
	InModuleInstance.EndTickFunction.Run(0.0f);
}

#endif

void FModuleEventTickFunction::AddSubsequent(UObject* InObject, FTickFunction& InTickFunction)
{
	auto FindExistingSubsequent = [InObject, &InTickFunction](const FTickPrerequisite& InSubsequent)
	{
		return InSubsequent.PrerequisiteObject == InObject && InSubsequent.PrerequisiteTickFunction == &InTickFunction;
	};

	InTickFunction.AddPrerequisite(ModuleInstance->GetObject(), *this);
	if(!ExternalSubsequents.ContainsByPredicate(FindExistingSubsequent))
	{
		ExternalSubsequents.Emplace(InObject, InTickFunction);
	}
}

void FModuleEventTickFunction::RemoveSubsequent(UObject* InObject, FTickFunction& InTickFunction)
{
	auto FindExistingSubsequent = [InObject, &InTickFunction](const FTickPrerequisite& InSubsequent)
	{
		return InSubsequent.PrerequisiteObject == InObject && InSubsequent.PrerequisiteTickFunction == &InTickFunction;
	};

	InTickFunction.RemovePrerequisite(ModuleInstance->GetObject(), *this);
	ExternalSubsequents.RemoveAllSwap(FindExistingSubsequent, EAllowShrinking::No);
}

void FModuleEventTickFunction::RemoveAllExternalSubsequents()
{
	for(FTickPrerequisite& Subsequent : ExternalSubsequents)
	{
		if(FTickFunction* TickFunction = Subsequent.Get())
		{
			TickFunction->RemovePrerequisite(ModuleInstance->GetObject(), *this);
		}
	}

	ExternalSubsequents.Reset();
}

FString FModuleEventTickFunction::DiagnosticMessage()
{
	TStringBuilder<256> Builder;
	Builder.Append(TEXT("AnimNext: "));
	EventName.AppendString(Builder);
	return Builder.ToString();
}

}
