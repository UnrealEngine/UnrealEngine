// Copyright Epic Games, Inc. All Rights Reserved.

#include "Module/RigUnit_AnimNextModuleEvents.h"

#include "Component/AnimNextWorldSubsystem.h"
#include "Engine/World.h"
#include "Module/AnimNextModuleInstance.h"

namespace UE::AnimNext::CVars
{
	// Expose control over whether or not the AnimNext binding execution should happen before others in the tick group
	// This can allow them to dispatch animation jobs earlier, helping hide their latency
	static TAutoConsoleVariable<bool> CVarHighPriorityAnimNextExecuteBindingsTick(
		TEXT("a.AnimNext.HighPriorityAnimNextExecuteBindingsTick"),
		false,
		TEXT("If true, then schedule the AnimNext binding execution in a high priority tick group before other ticks."));
}

FRigUnit_AnimNextExecuteBindings_GT_Execute()
{
}

UE::AnimNext::FModuleEventBindingFunction FRigUnit_AnimNextExecuteBindings_GT::GetBindingFunction() const
{
	return [](const UE::AnimNext::FTickFunctionBindingContext& InContext, FTickFunction& InTickFunction)
	{
		InTickFunction.TickGroup = ETickingGroup::TG_PrePhysics;
		InTickFunction.bRunOnAnyThread = false;

		// Add prerequisite on this for all subsequent tick functions (assumes tick functions are sorted by phase)
		TArrayView<UE::AnimNext::FModuleEventTickFunction> TickFunctions = InContext.ModuleInstance.GetTickFunctions();
		for(int32 TickFunctionIndex = InContext.EventIndex + 1; TickFunctionIndex <TickFunctions.Num(); ++TickFunctionIndex)
		{
			FTickFunction& TickFunction = TickFunctions[TickFunctionIndex];
			TickFunction.AddPrerequisite(InContext.ModuleInstance.GetObject(), TickFunctions[InContext.EventIndex]);
		}

		const bool bHighPriority = UE::AnimNext::CVars::CVarHighPriorityAnimNextExecuteBindingsTick.GetValueOnGameThread();
		if (InTickFunction.bHighPriority != bHighPriority)
		{
			InTickFunction.SetPriorityIncludingPrerequisites(bHighPriority);
		}
	};
}

FRigUnit_AnimNextExecuteBindings_WT_Execute()
{
}

UE::AnimNext::FModuleEventBindingFunction FRigUnit_AnimNextExecuteBindings_WT::GetBindingFunction() const
{
	return [](const UE::AnimNext::FTickFunctionBindingContext& InContext, FTickFunction& InTickFunction)
	{
		InTickFunction.TickGroup = ETickingGroup::TG_PrePhysics;
		InTickFunction.bRunOnAnyThread = true; 

		// Add prerequisite on this for all subsequent tick functions (assumes tick functions are sorted by phase)
		TArrayView<UE::AnimNext::FModuleEventTickFunction> TickFunctions = InContext.ModuleInstance.GetTickFunctions();
		for(int32 TickFunctionIndex = InContext.EventIndex + 1; TickFunctionIndex <TickFunctions.Num(); ++TickFunctionIndex)
		{
			FTickFunction& TickFunction = TickFunctions[TickFunctionIndex];
			TickFunction.AddPrerequisite(InContext.ModuleInstance.GetObject(), TickFunctions[InContext.EventIndex]);
		}

		const bool bHighPriority = UE::AnimNext::CVars::CVarHighPriorityAnimNextExecuteBindingsTick.GetValueOnGameThread();
		if (InTickFunction.bHighPriority != bHighPriority)
		{
			InTickFunction.SetPriorityIncludingPrerequisites(bHighPriority);
		}
	};
}

FRigUnit_AnimNextInitializeEvent_Execute()
{
	FAnimNextModuleInstance& ModuleInstance = ExecuteContext.GetContextData<FAnimNextModuleContextData>().GetModuleInstance();

	// Queue a GT task to disable ourselves (we can only enable/disable tick functions on the GT)
	FAnimNextModuleInstance::RunTaskOnGameThread([ModuleHandle = ModuleInstance.Handle, WeakObject = TWeakObjectPtr<UObject>(ModuleInstance.Object)]()
	{
		UObject* Object = WeakObject.Get();
		if (Object == nullptr)
		{
			return;
		}
		UAnimNextWorldSubsystem* WorldSubsystem = UAnimNextWorldSubsystem::Get(Object);
		if (WorldSubsystem == nullptr)
		{
			return;
		}
		WorldSubsystem->DisableInitializeEvent(ModuleHandle);
	});
}

UE::AnimNext::FModuleEventBindingFunction FRigUnit_AnimNextInitializeEvent::GetBindingFunction() const
{
	return [](const UE::AnimNext::FTickFunctionBindingContext& InContext, FTickFunction& InTickFunction)
	{
		InContext.ModuleInstance.InitializeEventIndex = InContext.EventIndex;

		InTickFunction.TickGroup = ETickingGroup::TG_PrePhysics;

		// Add prerequisite on this for all subsequent tick functions (assumes tick functions are sorted by phase)
		TArrayView<UE::AnimNext::FModuleEventTickFunction> TickFunctions = InContext.ModuleInstance.GetTickFunctions();
		for(int32 TickFunctionIndex = InContext.EventIndex + 1; TickFunctionIndex < TickFunctions.Num(); ++TickFunctionIndex)
		{
			FTickFunction& TickFunction = TickFunctions[TickFunctionIndex];
			TickFunction.AddPrerequisite(InContext.ModuleInstance.GetObject(), TickFunctions[InContext.EventIndex]);
		}
	};
}

FRigUnit_AnimNextPrePhysicsEvent_Execute()
{
}

UE::AnimNext::FModuleEventBindingFunction FRigUnit_AnimNextPrePhysicsEvent::GetBindingFunction() const
{
	return [](const UE::AnimNext::FTickFunctionBindingContext& InContext, FTickFunction& InTickFunction)
	{
		InTickFunction.TickGroup = ETickingGroup::TG_PrePhysics;
	};
}

FRigUnit_AnimNextPostPhysicsEvent_Execute()
{
}

UE::AnimNext::FModuleEventBindingFunction FRigUnit_AnimNextPostPhysicsEvent::GetBindingFunction() const
{
	return [](const UE::AnimNext::FTickFunctionBindingContext& InContext, FTickFunction& InTickFunction)
	{
		InTickFunction.TickGroup = ETickingGroup::TG_PostPhysics;
	};
}