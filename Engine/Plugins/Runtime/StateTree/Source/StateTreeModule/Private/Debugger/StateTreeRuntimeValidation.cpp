// Copyright Epic Games, Inc. All Rights Reserved.

#include "Debugger/StateTreeRuntimeValidation.h"
#include "Debugger/StateTreeRuntimeValidationInstanceData.h"

#if WITH_STATETREE_DEBUG
#include "HAL/IConsoleManager.h"
#include "StateTree.h"
#endif

namespace UE::StateTree::Debug
{
#if WITH_STATETREE_DEBUG

namespace Private
{
bool RuntimeValidationThreadingAccessDetector = false;
static FAutoConsoleVariableRef CVarRuntimeValidationThreadingAccessDetector(
	TEXT("StateTree.RuntimeValidation.MultithreadAccessDetector"),
	RuntimeValidationThreadingAccessDetector,
	TEXT("Test if an execution context is accessed from different threads at the same time.")
);

bool RuntimeValidationContext = true;
static FAutoConsoleVariableRef CVarRuntimeValidationContext(
	TEXT("StateTree.RuntimeValidation.Context"),
	RuntimeValidationContext,
	TEXT("Test if the context creation parameters are the same between each creation of StateTreeExecutionContext.")
);

bool RuntimeValidationEnterExitState = true;
static FAutoConsoleVariableRef CVarRuntimeValidationEnterExitState(
	TEXT("StateTree.RuntimeValidation.EnterExitState"),
	RuntimeValidationEnterExitState,
	TEXT("Test that if a node get a EnterState, it will receive an ExitState.\n"
		"Test that if a node get a ExitState, it did receive an EnterState before.")
);

FString NodeToString(const UObject* Obj, FGuid Id)
{
	TStringBuilderWithBuffer<TCHAR, 128> Buffer;
	if (Obj)
	{
		Obj->GetPathName(nullptr, Buffer);
	}
	Buffer << TEXT(':');
	Buffer << Id;
	return Buffer.ToString();
}
} // namespace Private

FRuntimeValidationInstanceData::~FRuntimeValidationInstanceData()
{
	if (Private::RuntimeValidationEnterExitState)
	{
		for (const FNodeStatePair& Pair : NodeStates)
		{
			if (EnumHasAllFlags(Pair.State, EState::BetweenEnterExitState))
			{
				ensureAlwaysMsgf(false, TEXT("Tree exited. Missing ExitState on %s."), *Private::NodeToString(StateTree.Get(), Pair.Id));
				Private::RuntimeValidationEnterExitState = false;
			}
		}
	}
}

void FRuntimeValidationInstanceData::SetContext(const UObject* InNewOwner, const UStateTree* InNewStateTree)
{
	TWeakObjectPtr<const UStateTree> NewStateTree = InNewStateTree;
	TWeakObjectPtr<const UObject> NewOwner = InNewOwner;
	if (Private::RuntimeValidationContext)
	{
		if (StateTree.IsValid() && StateTree != NewStateTree)
		{
			ensureAlwaysMsgf(false, TEXT("StateTree runtime check failed: The StateTree '%s' is different from the previously set '%s'.\n"
				"Make sure you initialize FStateTreeExecutionContext with the same value every time.\n"
				"Auto deactivate Runtime check StateTree.RuntimeValidation.Context to prevent reporting the same error multiple times.")
				, InNewStateTree ? *InNewStateTree->GetFullName() : TEXT("StateTree"), *StateTree.Get()->GetFullName());
			Private::RuntimeValidationContext = false;
		}
		if (Owner.IsValid() && Owner != NewOwner)
		{
			ensureAlwaysMsgf(false, TEXT("StateTree runtime check failed: The owner '%s' is different from the previously set '%s'.\n"
				"Make sure you initialize FStateTreeExecutionContext with the same values every time.\n"
				"Auto deactivate Runtime check StateTree.RuntimeValidation.Context to prevent reporting the same error multiple times.")
				, InNewOwner ? *InNewOwner->GetFullName() : TEXT("owner"), *Owner.Get()->GetFullName());
			Private::RuntimeValidationContext = false;
		}
	}
	StateTree = NewStateTree;
	Owner = NewOwner;
}

void FRuntimeValidationInstanceData::AcquireAccess()
{
	if (Private::RuntimeValidationThreadingAccessDetector)
	{
		AccessDetector.AcquireWriteAccess();
	}
}

void FRuntimeValidationInstanceData::ReleaseAccess()
{
	if (Private::RuntimeValidationThreadingAccessDetector)
	{
		AccessDetector.ReleaseWriteAccess();
	}
}

void FRuntimeValidationInstanceData::NodeEnterState(FGuid Id)
{
	FNodeStatePair* Found = NodeStates.FindByPredicate([Id](const FNodeStatePair& Other)
	{
		return Other.Id == Id;
	});
	if (Found)
	{
		if (Private::RuntimeValidationEnterExitState && EnumHasAllFlags(Found->State, EState::BetweenEnterExitState))
		{
			ensureAlwaysMsgf(false, TEXT("StateTree runtime check failed: EnterState executed on node %s without an ExitState.\n"
				"Auto deactivate Runtime check StateTree.RuntimeValidation.EnterExitState to prevent reporting the same error multiple times.")
				, *Private::NodeToString(Owner.Get(), Id));
			Private::RuntimeValidationEnterExitState = false;
		}
		EnumAddFlags(Found->State, EState::BetweenEnterExitState);
	}
	else
	{
		NodeStates.Add(FNodeStatePair{.Id = Id, .State = EState::BetweenEnterExitState });
	}
}

void FRuntimeValidationInstanceData::NodeExitState(FGuid Id)
{
	FNodeStatePair* Found = NodeStates.FindByPredicate([Id](const FNodeStatePair& Other)
	{
		return Other.Id == Id;
	});
	if (Found)
	{
		if (Private::RuntimeValidationEnterExitState && !EnumHasAllFlags(Found->State, EState::BetweenEnterExitState))
		{
			ensureAlwaysMsgf(false, TEXT("StateTree runtime check failed: ExitState executed on node %s without an EnterState.\n"
				"Auto deactivate Runtime check StateTree.RuntimeValidation.EnterExitState to prevent reporting the same error multiple times.")
				, *Private::NodeToString(Owner.Get(), Id));
			Private::RuntimeValidationEnterExitState = false;
		}
		EnumRemoveFlags(Found->State, EState::BetweenEnterExitState);
	}
	else if (Private::RuntimeValidationEnterExitState)
	{
		ensureAlwaysMsgf(false, TEXT("StateTree runtime check failed: ExitState executed on node %s without an EnterState.\n"
			"Auto deactivate Runtime check StateTree.RuntimeValidation.EnterExitState to prevent reporting the same error multiple times.")
			, *Private::NodeToString(Owner.Get(), Id));
		Private::RuntimeValidationEnterExitState = false;
	}
}
#endif //WITH_STATETREE_DEBUG

/**
 * 
 */


#if WITH_STATETREE_DEBUG
FRuntimeValidation::FRuntimeValidation(gsl::not_null<FRuntimeValidationInstanceData*> Instance)
	: RuntimeValidationData(Instance)
{
}

FRuntimeValidationInstanceData* FRuntimeValidation::GetInstanceData() const
{
	return RuntimeValidationData;
}

void FRuntimeValidation::SetContext(const UObject* Owner, const UStateTree* StateTree) const
{
	if (RuntimeValidationData)
	{
		RuntimeValidationData->SetContext(Owner, StateTree);
	}
}

void FRuntimeValidation::AcquireAccess() const
{
	if (RuntimeValidationData)
	{
		RuntimeValidationData->AcquireAccess();
	}
}

void FRuntimeValidation::ReleaseAccess() const
{
	if (RuntimeValidationData)
	{
		RuntimeValidationData->ReleaseAccess();
	}
}

#else

void FRuntimeValidation::SetContext(const UObject*, const UStateTree*) const
{
}

void FRuntimeValidation::AcquireAccess() const
{
}

void FRuntimeValidation::ReleaseAccess() const
{
}

#endif //WITH_STATETREE_DEBUG

} // UE::StateTree::Debug


