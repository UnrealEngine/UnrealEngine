// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeNodeRulesPrivate.h"

#include "Blueprint/StateTreeConditionBlueprintBase.h"
#include "Blueprint/StateTreeConsiderationBlueprintBase.h"
#include "Blueprint/StateTreeEvaluatorBlueprintBase.h"
#include "Blueprint/StateTreeTaskBlueprintBase.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/Guid.h"
#include "StateTree.h"
#include "StateTreeConditionBase.h"
#include "StateTreeConsiderationBase.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorNode.h"
#include "StateTreeEvaluatorBase.h"
#include "StateTreePropertyBindings.h"
#include "StateTreeSchema.h"
#include "StateTreeState.h"
#include "StateTreeTaskBase.h"
#include "StateTreeTypes.h"
#include "UObject/Stack.h"

namespace UE::StateTree::Editor::Private
{

static const TCHAR* GetNodeKindName(const EStateTreeBindableStructSource InKind)
{
	switch (InKind)
	{
	case EStateTreeBindableStructSource::Condition:
		return TEXT("enter condition");
	case EStateTreeBindableStructSource::Consideration:
		return TEXT("consideration");
	case EStateTreeBindableStructSource::Task:
		return TEXT("task");
	case EStateTreeBindableStructSource::GlobalTask:
		return TEXT("global task");
	case EStateTreeBindableStructSource::Evaluator:
		return TEXT("evaluator");
	default:
		checkNoEntry();
		return TEXT("node");
	}
}

static const UScriptStruct* GetNodeKindBaseStruct(const EStateTreeBindableStructSource InKind)
{
	switch (InKind)
	{
	case EStateTreeBindableStructSource::Condition:
		return FStateTreeConditionBase::StaticStruct();
	case EStateTreeBindableStructSource::Consideration:
		return FStateTreeConsiderationBase::StaticStruct();
	case EStateTreeBindableStructSource::Task:
	case EStateTreeBindableStructSource::GlobalTask:
		return FStateTreeTaskBase::StaticStruct();
	case EStateTreeBindableStructSource::Evaluator:
		return FStateTreeEvaluatorBase::StaticStruct();
	default:
		checkNoEntry();
		return nullptr;
	}
}

/** A wrapper added as a struct has no Blueprint class, so it would be an empty node. */
static bool IsBlueprintNodeWrapper(const UScriptStruct& InNodeStruct)
{
	return InNodeStruct.IsChildOf(FStateTreeBlueprintConditionWrapper::StaticStruct())
		|| InNodeStruct.IsChildOf(FStateTreeBlueprintConsiderationWrapper::StaticStruct())
		|| InNodeStruct.IsChildOf(FStateTreeBlueprintEvaluatorWrapper::StaticStruct())
		|| InNodeStruct.IsChildOf(FStateTreeBlueprintTaskWrapper::StaticStruct());
}

/** Validation (e.g. on compile) clears a kind of node the schema does not allow, so it is refused when added. */
static bool RaiseScriptErrorIfKindRefused(const UStateTreeSchema& InSchema, const EStateTreeBindableStructSource InKind)
{
	const TCHAR* Refusal = nullptr;
	switch (InKind)
	{
	case EStateTreeBindableStructSource::Condition:
		Refusal = InSchema.AllowEnterConditions() ? nullptr : TEXT("does not allow enter conditions");
		break;
	case EStateTreeBindableStructSource::Consideration:
		Refusal = InSchema.AllowUtilityConsiderations() ? nullptr : TEXT("does not allow utility considerations");
		break;
	case EStateTreeBindableStructSource::Task:
		Refusal = InSchema.AllowMultipleTasks() ? nullptr : TEXT("gives each state a single task instead of a task list");
		break;
	case EStateTreeBindableStructSource::Evaluator:
		Refusal = InSchema.AllowEvaluators() ? nullptr : TEXT("does not allow evaluators");
		break;
	default:
		break;
	}

	if (Refusal)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Schema '%s' %s."), *InSchema.GetClass()->GetName(), Refusal));
		return true;
	}
	return false;
}

bool RaiseScriptErrorIfNodeRefused(const UStateTreeEditorData* InEditorData, const EStateTreeBindableStructSource InKind, const UScriptStruct* InNodeStruct)
{
	if (InNodeStruct == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Pass the %s struct to add; got None."), GetNodeKindName(InKind)));
		return true;
	}

	if (!InNodeStruct->IsChildOf(GetNodeKindBaseStruct(InKind)))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a State Tree %s struct."), *InNodeStruct->GetName(), GetNodeKindName(InKind)));
		return true;
	}

	if (IsBlueprintNodeWrapper(*InNodeStruct))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' wraps a Blueprint node; add the Blueprint class instead."), *InNodeStruct->GetName()));
		return true;
	}

	const UStateTreeSchema* Schema = InEditorData ? InEditorData->Schema.Get() : nullptr;
	if (Schema == nullptr)
	{
		return false;
	}

	if (RaiseScriptErrorIfKindRefused(*Schema, InKind))
	{
		return true;
	}

	if (!Schema->IsStructAllowed(InNodeStruct))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Schema '%s' does not allow %s '%s'."), *Schema->GetClass()->GetName(), GetNodeKindName(InKind), *InNodeStruct->GetName()));
		return true;
	}
	return false;
}

bool RaiseScriptErrorIfBlueprintNodeRefused(const UStateTreeEditorData* InEditorData, const EStateTreeBindableStructSource InKind, const UClass* InNodeClass)
{
	if (InNodeClass == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Pass the Blueprint %s class to add; got None."), GetNodeKindName(InKind)));
		return true;
	}

	// The node picker never offers an abstract class, and instancing one asserts.
	if (InNodeClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Blueprint %s class '%s' is abstract; pass a class derived from it."), GetNodeKindName(InKind), *InNodeClass->GetName()));
		return true;
	}

	const UStateTreeSchema* Schema = InEditorData ? InEditorData->Schema.Get() : nullptr;
	if (Schema == nullptr)
	{
		return false;
	}

	if (RaiseScriptErrorIfKindRefused(*Schema, InKind))
	{
		return true;
	}

	if (!Schema->IsClassAllowed(InNodeClass))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Schema '%s' does not allow Blueprint %s '%s'."), *Schema->GetClass()->GetName(), GetNodeKindName(InKind), *InNodeClass->GetName()));
		return true;
	}
	return false;
}


bool RaiseScriptErrorIfStateTypeRefused(const UStateTreeEditorData* InEditorData, const EStateTreeStateType InStateType)
{
	// C++ callers may not check the returned state, so they keep it, and the compiler rejects the type.
	if (FFrame::GetThreadLocalTopStackFrame() == nullptr)
	{
		return false;
	}

	const UStateTreeSchema* Schema = InEditorData ? InEditorData->Schema.Get() : nullptr;
	if (Schema && !Schema->IsStateTypeAllowed(InStateType))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Schema '%s' does not allow state type '%s'."), *Schema->GetClass()->GetName(), *UEnum::GetValueAsString(InStateType)));
		return true;
	}
	return false;
}

FString GetScriptErrorName(const UStateTreeState& InState)
{
	// The path, because state names need not be unique and a new state is unnamed.
	return FString::Printf(TEXT("state '%s'"), *InState.GetPath());
}

FString GetScriptErrorName(const UStateTreeEditorData& InEditorData)
{
	return FString::Printf(TEXT("State Tree '%s'"), *GetNameSafe(InEditorData.GetTypedOuter<UStateTree>()));
}

int32 FindStateIndexOrRaiseScriptError(const TConstArrayView<TObjectPtr<UStateTreeState>> InStates, const UStateTreeState* InState,
	const TCHAR* InRole, const TCHAR* InVerb, const FString& InOwnerName)
{
	if (InState == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Pass the %s to %s in %s; got None."), InRole, InVerb, *InOwnerName));
		return INDEX_NONE;
	}

	const int32 Index = InStates.IndexOfByKey(InState);
	if (Index == INDEX_NONE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State '%s' is not a %s of %s."), *InState->GetPath(), InRole, *InOwnerName));
	}
	return Index;
}

int32 FindNodeIndexOrRaiseScriptError(const TConstArrayView<FStateTreeEditorNode> InNodes, const FGuid& InNodeID,
	const EStateTreeBindableStructSource InKind, const FString& InOwnerName)
{
	const int32 Index = InNodes.IndexOfByPredicate([&InNodeID](const FStateTreeEditorNode& Node)
		{
			return Node.ID == InNodeID;
		});
	if (Index == INDEX_NONE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("No %s with ID '%s' in %s."), GetNodeKindName(InKind), *InNodeID.ToString(), *InOwnerName));
	}
	return Index;
}

bool RaiseScriptErrorIfMoveIndexInvalid(const int32 InIndex, const int32 InCount, const TCHAR* InItems, const FString& InOwnerName)
{
	if (InIndex < 0 || InIndex >= InCount)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Index %d is out of range for the %s of %s (count %d)."), InIndex, InItems, *InOwnerName, InCount));
		return true;
	}
	return false;
}

}
