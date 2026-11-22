// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeNodeRulesPrivate.h"

#include "Blueprint/StateTreeConditionBlueprintBase.h"
#include "Blueprint/StateTreeConsiderationBlueprintBase.h"
#include "Blueprint/StateTreeEvaluatorBlueprintBase.h"
#include "Blueprint/StateTreeTaskBlueprintBase.h"
#include "GameplayTagContainer.h"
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
#include "StructUtils/InstancedStruct.h"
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

static const TCHAR* const TransitionConditionKindName =TEXT("transition condition");

/** InSchemaKind is the kind whose schema switch must allow the node, or null when no switch governs it. */
static bool RaiseScriptErrorIfNodeStructRefused(const UStateTreeEditorData* InEditorData, const TCHAR* InKindName, const UScriptStruct* InBaseStruct,
	const EStateTreeBindableStructSource* InSchemaKind, const UScriptStruct* InNodeStruct)
{
	if (InNodeStruct == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Pass the %s struct to add; got None."), InKindName));
		return true;
	}

	if (!InNodeStruct->IsChildOf(InBaseStruct))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a State Tree %s struct."), *InNodeStruct->GetName(), InKindName));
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

	if (InSchemaKind && RaiseScriptErrorIfKindRefused(*Schema, *InSchemaKind))
	{
		return true;
	}

	if (!Schema->IsStructAllowed(InNodeStruct))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Schema '%s' does not allow %s '%s'."), *Schema->GetClass()->GetName(), InKindName, *InNodeStruct->GetName()));
		return true;
	}
	return false;
}

/** As RaiseScriptErrorIfNodeStructRefused, for a Blueprint node class. */
static bool RaiseScriptErrorIfNodeClassRefused(const UStateTreeEditorData* InEditorData, const TCHAR* InKindName, const EStateTreeBindableStructSource* InSchemaKind,
	const UClass* InNodeClass)
{
	if (InNodeClass == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Pass the Blueprint %s class to add; got None."), InKindName));
		return true;
	}

	// The node picker never offers an abstract class, and instancing one asserts.
	if (InNodeClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Blueprint %s class '%s' is abstract; pass a class derived from it."), InKindName, *InNodeClass->GetName()));
		return true;
	}

	const UStateTreeSchema* Schema = InEditorData ? InEditorData->Schema.Get() : nullptr;
	if (Schema == nullptr)
	{
		return false;
	}

	if (InSchemaKind && RaiseScriptErrorIfKindRefused(*Schema, *InSchemaKind))
	{
		return true;
	}

	if (!Schema->IsClassAllowed(InNodeClass))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Schema '%s' does not allow Blueprint %s '%s'."), *Schema->GetClass()->GetName(), InKindName, *InNodeClass->GetName()));
		return true;
	}
	return false;
}

bool RaiseScriptErrorIfNodeRefused(const UStateTreeEditorData* InEditorData, const EStateTreeBindableStructSource InKind, const UScriptStruct* InNodeStruct)
{
	return RaiseScriptErrorIfNodeStructRefused(InEditorData, GetNodeKindName(InKind), GetNodeKindBaseStruct(InKind), &InKind, InNodeStruct);
}

bool RaiseScriptErrorIfBlueprintNodeRefused(const UStateTreeEditorData* InEditorData, const EStateTreeBindableStructSource InKind, const UClass* InNodeClass)
{
	return RaiseScriptErrorIfNodeClassRefused(InEditorData, GetNodeKindName(InKind), &InKind, InNodeClass);
}

bool RaiseScriptErrorIfTransitionConditionRefused(const UStateTreeEditorData* InEditorData, const UScriptStruct* InConditionStruct)
{
	// Base condition structs, the engine's and those of other modules, declare no instance data, and the compiler refuses a node
	// without it. Hidden does not mark a base: concrete conditions are hidden from the node picker too.
	if (InConditionStruct && InConditionStruct->IsChildOf(FStateTreeConditionBase::StaticStruct()) && !IsBlueprintNodeWrapper(*InConditionStruct))
	{
		FInstancedStruct Condition;
		Condition.InitializeAs(InConditionStruct);
		if (Condition.Get<const FStateTreeConditionBase>().GetInstanceDataType() == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is a base State Tree %s struct without instance data, which the compiler refuses; pass a struct derived from it."),
				*InConditionStruct->GetName(), TransitionConditionKindName));
			return true;
		}
	}

	return RaiseScriptErrorIfNodeStructRefused(InEditorData, TransitionConditionKindName, FStateTreeConditionBase::StaticStruct(), nullptr, InConditionStruct);
}

bool RaiseScriptErrorIfBlueprintTransitionConditionRefused(const UStateTreeEditorData* InEditorData, const UClass* InConditionClass)
{
	return RaiseScriptErrorIfNodeClassRefused(InEditorData, TransitionConditionKindName, nullptr, InConditionClass);
}

static bool IsTransitionTriggerOffered(const EStateTreeTransitionTrigger InTrigger)
{
	switch (InTrigger)
	{
	case EStateTreeTransitionTrigger::OnStateCompleted:
	case EStateTreeTransitionTrigger::OnStateSucceeded:
	case EStateTreeTransitionTrigger::OnStateFailed:
	case EStateTreeTransitionTrigger::OnTick:
	case EStateTreeTransitionTrigger::OnEvent:
	case EStateTreeTransitionTrigger::OnDelegate:
		return true;
	default:
		return false;
	}
}

static bool IsTransitionTypeOffered(const EStateTreeTransitionType InType)
{
	switch (InType)
	{
	case EStateTreeTransitionType::None:
	case EStateTreeTransitionType::Succeeded:
	case EStateTreeTransitionType::Failed:
	case EStateTreeTransitionType::GotoState:
	case EStateTreeTransitionType::Parent:
	case EStateTreeTransitionType::NextState:
	case EStateTreeTransitionType::NextSelectableState:
	case EStateTreeTransitionType::NextParent:
	case EStateTreeTransitionType::NextSelectableParent:
		return true;
	default:
		return false;
	}
}

bool RaiseScriptErrorIfTransitionRefused(const UStateTreeState& InState, const EStateTreeTransitionTrigger InTrigger, const EStateTreeTransitionType InType,
	const UStateTreeState* InTargetState, const FGameplayTag& InEventTag)
{
	if (!IsTransitionTriggerOffered(InTrigger))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a transition trigger."), *UEnum::GetValueAsString(InTrigger)));
		return true;
	}

	if (!IsTransitionTypeOffered(InType))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a transition type."), *UEnum::GetValueAsString(InType)));
		return true;
	}

	if (InType == EStateTreeTransitionType::None && EnumHasAnyFlags(InTrigger, EStateTreeTransitionTrigger::OnStateCompleted))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("A transition on '%s' must go somewhere; type 'EStateTreeTransitionType::None' is only for the other triggers."),
			*UEnum::GetValueAsString(InTrigger)));
		return true;
	}

	if (InType == EStateTreeTransitionType::GotoState)
	{
		if (InTargetState == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Pass the target state of the Go To State transition on %s; got None."), *GetScriptErrorName(InState)));
			return true;
		}

		// The editor lists only the states reachable from the subtrees of the tree being edited. A removed state keeps the editor
		// data as its outer, so the outer alone does not tell.
		const UStateTreeEditorData* EditorData = InState.GetTypedOuter<UStateTreeEditorData>();
		const auto IsInTree = [EditorData](const UStateTreeState& State)
			{
				const UStateTreeState* Root = State.GetRootState();
				return State.GetTypedOuter<UStateTreeEditorData>() == EditorData
					&& EditorData->SubTrees.ContainsByPredicate([Root](const TObjectPtr<UStateTreeState>& SubTree) { return SubTree == Root; });
			};

		if (EditorData == nullptr || !IsInTree(InState))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Cannot add a Go To State transition to %s: it is not in a State Tree."),*GetScriptErrorName(InState)));
			return true;
		}

		if (!IsInTree(*InTargetState))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State '%s' is not in the State Tree of %s."), *InTargetState->GetPath(), *GetScriptErrorName(InState)));
			return true;
		}

		// The picker hides these states, and the compiler refuses a transition to them.
		if (InTargetState->SelectionBehavior == EStateTreeStateSelectionBehavior::None)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State '%s' cannot be selected (its selection behavior is None), so a transition cannot go to it."),
				*InTargetState->GetPath()));
			return true;
		}
	}
	else if (InTargetState)
	{
		// A target would make the transition a Go To State and drop the type.
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Only a Go To State transition takes a target state; got '%s' with state '%s'."),
			*UEnum::GetValueAsString(InType), *InTargetState->GetPath()));
		return true;
	}

	if (InEventTag.IsValid() && InTrigger != EStateTreeTransitionTrigger::OnEvent)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Only an On Event transition takes an event tag; got '%s' with tag '%s'."),
			*UEnum::GetValueAsString(InTrigger), *InEventTag.ToString()));
		return true;
	}

	// The compiler needs a tag or a payload, and script cannot set the payload.
	if (!InEventTag.IsValid() && InTrigger == EStateTreeTransitionTrigger::OnEvent)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Pass the event tag of the On Event transition on %s; got an empty tag."), *GetScriptErrorName(InState)));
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

static int32 FindNamedNodeIndexOrRaiseScriptError(const TConstArrayView<FStateTreeEditorNode> InNodes, const FGuid& InNodeID, const TCHAR* InKindName, const FString& InOwnerName)
{
	const int32 Index = InNodes.IndexOfByPredicate([&InNodeID](const FStateTreeEditorNode& Node)
		{
			return Node.ID == InNodeID;
		});
	if (Index == INDEX_NONE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("No %s with ID '%s' in %s."), InKindName, *InNodeID.ToString(), *InOwnerName));
	}
	return Index;
}

int32 FindNodeIndexOrRaiseScriptError(const TConstArrayView<FStateTreeEditorNode> InNodes, const FGuid& InNodeID,
	const EStateTreeBindableStructSource InKind, const FString& InOwnerName)
{
	return FindNamedNodeIndexOrRaiseScriptError(InNodes, InNodeID, GetNodeKindName(InKind), InOwnerName);
}

int32 FindTransitionConditionIndexOrRaiseScriptError(const TConstArrayView<FStateTreeEditorNode> InConditions, const FGuid& InConditionID, const FString& InOwnerName)
{
	return FindNamedNodeIndexOrRaiseScriptError(InConditions, InConditionID, TransitionConditionKindName, InOwnerName);
}

int32 FindTransitionIndexOrRaiseScriptError(const TConstArrayView<FStateTreeTransition> InTransitions, const FGuid& InTransitionID, const FString& InOwnerName)
{
	const int32 Index = InTransitions.IndexOfByPredicate([&InTransitionID](const FStateTreeTransition& Transition)
		{
			return Transition.ID == InTransitionID;
		});
	if (Index == INDEX_NONE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("No transition with ID '%s' in %s."), *InTransitionID.ToString(), *InOwnerName));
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
