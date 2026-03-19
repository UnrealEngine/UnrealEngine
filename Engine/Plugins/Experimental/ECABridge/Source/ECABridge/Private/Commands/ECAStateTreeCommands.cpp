// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ECAStateTreeCommands.h"
#include "Commands/ECACommand.h"
#include "StateTree.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"
#include "StateTreeEditorNode.h"
#include "StateTreeSchema.h"
#include "StateTreeNodeBase.h"

// Register the command
REGISTER_ECA_COMMAND(FECACommand_GetStateTreeInfo)

//------------------------------------------------------------------------------
// Helper: Convert enum to string
//------------------------------------------------------------------------------

static FString StateTypeToString(EStateTreeStateType Type)
{
	switch (Type)
	{
	case EStateTreeStateType::State:       return TEXT("State");
	case EStateTreeStateType::Group:       return TEXT("Group");
	case EStateTreeStateType::Linked:      return TEXT("Linked");
	case EStateTreeStateType::LinkedAsset: return TEXT("LinkedAsset");
	case EStateTreeStateType::Subtree:     return TEXT("Subtree");
	default:                               return TEXT("Unknown");
	}
}

static FString SelectionBehaviorToString(EStateTreeStateSelectionBehavior Behavior)
{
	switch (Behavior)
	{
	case EStateTreeStateSelectionBehavior::None:                                    return TEXT("None");
	case EStateTreeStateSelectionBehavior::TryEnterState:                           return TEXT("TryEnterState");
	case EStateTreeStateSelectionBehavior::TrySelectChildrenInOrder:                return TEXT("TrySelectChildrenInOrder");
	case EStateTreeStateSelectionBehavior::TrySelectChildrenAtRandom:               return TEXT("TrySelectChildrenAtRandom");
	case EStateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility:     return TEXT("TrySelectChildrenWithHighestUtility");
	case EStateTreeStateSelectionBehavior::TrySelectChildrenAtRandomWeightedByUtility: return TEXT("TrySelectChildrenAtRandomWeightedByUtility");
	case EStateTreeStateSelectionBehavior::TryFollowTransitions:                    return TEXT("TryFollowTransitions");
	default:                                                                        return TEXT("Unknown");
	}
}

static FString TransitionTriggerToString(EStateTreeTransitionTrigger Trigger)
{
	TArray<FString> Flags;
	if (EnumHasAnyFlags(Trigger, EStateTreeTransitionTrigger::OnStateSucceeded))
	{
		Flags.Add(TEXT("OnStateSucceeded"));
	}
	if (EnumHasAnyFlags(Trigger, EStateTreeTransitionTrigger::OnStateFailed))
	{
		Flags.Add(TEXT("OnStateFailed"));
	}
	if (EnumHasAnyFlags(Trigger, EStateTreeTransitionTrigger::OnTick))
	{
		Flags.Add(TEXT("OnTick"));
	}
	if (EnumHasAnyFlags(Trigger, EStateTreeTransitionTrigger::OnEvent))
	{
		Flags.Add(TEXT("OnEvent"));
	}
	if (EnumHasAnyFlags(Trigger, EStateTreeTransitionTrigger::OnDelegate))
	{
		Flags.Add(TEXT("OnDelegate"));
	}

	// Check for the combined OnStateCompleted (Succeeded | Failed)
	if (Flags.Contains(TEXT("OnStateSucceeded")) && Flags.Contains(TEXT("OnStateFailed")))
	{
		Flags.Remove(TEXT("OnStateSucceeded"));
		Flags.Remove(TEXT("OnStateFailed"));
		Flags.Insert(TEXT("OnStateCompleted"), 0);
	}

	return Flags.Num() > 0 ? FString::Join(Flags, TEXT(", ")) : TEXT("None");
}

static FString TransitionPriorityToString(EStateTreeTransitionPriority Priority)
{
	switch (Priority)
	{
	case EStateTreeTransitionPriority::None:     return TEXT("None");
	case EStateTreeTransitionPriority::Low:      return TEXT("Low");
	case EStateTreeTransitionPriority::Normal:   return TEXT("Normal");
	case EStateTreeTransitionPriority::Medium:   return TEXT("Medium");
	case EStateTreeTransitionPriority::High:     return TEXT("High");
	case EStateTreeTransitionPriority::Critical: return TEXT("Critical");
	default:                                     return TEXT("Unknown");
	}
}

//------------------------------------------------------------------------------
// GetStateTreeInfo
//------------------------------------------------------------------------------

FECACommandResult FECACommand_GetStateTreeInfo::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString AssetPath;
	if (!GetStringParam(Params, TEXT("asset_path"), AssetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: asset_path"));
	}

	int32 MaxDepth = -1;
	GetIntParam(Params, TEXT("max_depth"), MaxDepth, /*bRequired=*/false);

	// Load the state tree asset
	UStateTree* StateTree = LoadObject<UStateTree>(nullptr, *AssetPath);
	if (!StateTree)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("State Tree not found: %s"), *AssetPath));
	}

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("asset_path"), AssetPath);
	Result->SetStringField(TEXT("asset_name"), StateTree->GetName());
	Result->SetStringField(TEXT("asset_class"), TEXT("StateTree"));

	// Schema
	if (const UStateTreeSchema* Schema = StateTree->GetSchema())
	{
		Result->SetStringField(TEXT("schema"), Schema->GetClass()->GetName());
	}

#if WITH_EDITORONLY_DATA
	// Access editor data for the full tree structure
	UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(StateTree->EditorData);
	if (!EditorData)
	{
		return FECACommandResult::Error(TEXT("State Tree has no editor data (may not be compiled or is a runtime-only asset)"));
	}

	// Evaluators
	if (EditorData->Evaluators.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> EvaluatorsArray;
		for (const FStateTreeEditorNode& Evaluator : EditorData->Evaluators)
		{
			EvaluatorsArray.Add(MakeShared<FJsonValueObject>(SerializeEditorNode(Evaluator)));
		}
		Result->SetArrayField(TEXT("evaluators"), EvaluatorsArray);
	}

	// Global Tasks
	if (EditorData->GlobalTasks.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> GlobalTasksArray;
		for (const FStateTreeEditorNode& Task : EditorData->GlobalTasks)
		{
			GlobalTasksArray.Add(MakeShared<FJsonValueObject>(SerializeEditorNode(Task)));
		}
		Result->SetArrayField(TEXT("global_tasks"), GlobalTasksArray);
	}

	// State hierarchy (SubTrees are the top-level states)
	if (EditorData->SubTrees.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> StatesArray;
		for (const TObjectPtr<UStateTreeState>& SubTree : EditorData->SubTrees)
		{
			if (SubTree)
			{
				StatesArray.Add(MakeShared<FJsonValueObject>(SerializeState(SubTree, MaxDepth, 0)));
			}
		}
		Result->SetArrayField(TEXT("states"), StatesArray);
	}
#else
	return FECACommandResult::Error(TEXT("State Tree editor data is not available in non-editor builds"));
#endif

	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// SerializeState — recursive serialization of a state and its children
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_GetStateTreeInfo::SerializeState(
	const UStateTreeState* State, int32 MaxDepth, int32 CurrentDepth) const
{
	if (!State)
	{
		return MakeShared<FJsonObject>();
	}

	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();

	Obj->SetStringField(TEXT("name"), State->Name.ToString());
	Obj->SetStringField(TEXT("type"), StateTypeToString(State->Type));
	Obj->SetStringField(TEXT("id"), State->ID.ToString());
	Obj->SetBoolField(TEXT("enabled"), State->bEnabled);
	Obj->SetStringField(TEXT("selection_behavior"), SelectionBehaviorToString(State->SelectionBehavior));
	Obj->SetNumberField(TEXT("depth"), CurrentDepth);

	// GameplayTag
	if (State->Tag.IsValid())
	{
		Obj->SetStringField(TEXT("tag"), State->Tag.ToString());
	}

	// Description
	if (!State->Description.IsEmpty())
	{
		Obj->SetStringField(TEXT("description"), State->Description);
	}

	// Linked state/asset info
	if (State->Type == EStateTreeStateType::LinkedAsset && State->LinkedAsset)
	{
		Obj->SetStringField(TEXT("linked_asset"), State->LinkedAsset->GetPathName());
	}
#if WITH_EDITORONLY_DATA
	if (State->Type == EStateTreeStateType::Linked && State->LinkedSubtree.Name != NAME_None)
	{
		Obj->SetStringField(TEXT("linked_subtree"), State->LinkedSubtree.Name.ToString());
	}
#endif

	// Required event to enter
	if (State->bHasRequiredEventToEnter && State->RequiredEventToEnter.IsValid())
	{
		TSharedPtr<FJsonObject> EventObj = MakeShared<FJsonObject>();
		if (State->RequiredEventToEnter.Tag.IsValid())
		{
			EventObj->SetStringField(TEXT("tag"), State->RequiredEventToEnter.Tag.ToString());
		}
		if (State->RequiredEventToEnter.PayloadStruct)
		{
			EventObj->SetStringField(TEXT("payload_type"), State->RequiredEventToEnter.PayloadStruct->GetName());
		}
		Obj->SetObjectField(TEXT("required_event"), EventObj);
	}

	// Weight (for utility-based selection)
	if (State->Weight != 1.0f)
	{
		Obj->SetNumberField(TEXT("weight"), State->Weight);
	}

	// Custom tick rate
	if (State->bHasCustomTickRate)
	{
		Obj->SetNumberField(TEXT("custom_tick_rate"), State->CustomTickRate);
	}

	// Enter Conditions
	if (State->EnterConditions.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> ConditionsArray;
		for (const FStateTreeEditorNode& Condition : State->EnterConditions)
		{
			ConditionsArray.Add(MakeShared<FJsonValueObject>(SerializeEditorNode(Condition)));
		}
		Obj->SetArrayField(TEXT("enter_conditions"), ConditionsArray);
	}

	// Utility Considerations
	if (State->Considerations.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> ConsiderationsArray;
		for (const FStateTreeEditorNode& Consideration : State->Considerations)
		{
			ConsiderationsArray.Add(MakeShared<FJsonValueObject>(SerializeEditorNode(Consideration)));
		}
		Obj->SetArrayField(TEXT("considerations"), ConsiderationsArray);
	}

	// Tasks
	if (State->Tasks.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> TasksArray;
		for (const FStateTreeEditorNode& Task : State->Tasks)
		{
			TasksArray.Add(MakeShared<FJsonValueObject>(SerializeEditorNode(Task)));
		}
		Obj->SetArrayField(TEXT("tasks"), TasksArray);
	}

	// Single Task (used when schema calls for single task per state)
	if (State->SingleTask.Node.IsValid())
	{
		Obj->SetObjectField(TEXT("task"), SerializeEditorNode(State->SingleTask));
	}

	// Transitions
	if (State->Transitions.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> TransitionsArray;
		for (const FStateTreeTransition& Transition : State->Transitions)
		{
			TransitionsArray.Add(MakeShared<FJsonValueObject>(SerializeTransition(Transition)));
		}
		Obj->SetArrayField(TEXT("transitions"), TransitionsArray);
	}

	// Children (recursive)
	bool bShouldRecurse = (MaxDepth < 0 || CurrentDepth < MaxDepth);
	if (State->Children.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> ChildrenArray;
		for (const TObjectPtr<UStateTreeState>& Child : State->Children)
		{
			if (Child)
			{
				if (bShouldRecurse)
				{
					ChildrenArray.Add(MakeShared<FJsonValueObject>(SerializeState(Child, MaxDepth, CurrentDepth + 1)));
				}
				else
				{
					// Hit depth limit — just show name and child count
					TSharedPtr<FJsonObject> ShallowObj = MakeShared<FJsonObject>();
					ShallowObj->SetStringField(TEXT("name"), Child->Name.ToString());
					ShallowObj->SetStringField(TEXT("type"), StateTypeToString(Child->Type));
					ShallowObj->SetBoolField(TEXT("truncated"), true);
					ShallowObj->SetNumberField(TEXT("child_count"), Child->Children.Num());
					ChildrenArray.Add(MakeShared<FJsonValueObject>(ShallowObj));
				}
			}
		}
		Obj->SetArrayField(TEXT("children"), ChildrenArray);
	}

	return Obj;
}

//------------------------------------------------------------------------------
// SerializeEditorNode — serialize a task, condition, evaluator, or consideration
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_GetStateTreeInfo::SerializeEditorNode(
	const FStateTreeEditorNode& EditorNode) const
{
	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();

	// Node name
	FName NodeName = EditorNode.GetName();
	if (NodeName != NAME_None)
	{
		Obj->SetStringField(TEXT("name"), NodeName.ToString());
	}

	// Node struct type (e.g. "FStateTreeRunBehaviorTask", "FStateTreeCompareIntCondition")
	if (EditorNode.Node.IsValid())
	{
		const UScriptStruct* NodeStruct = EditorNode.Node.GetScriptStruct();
		if (NodeStruct)
		{
			Obj->SetStringField(TEXT("node_type"), NodeStruct->GetName());
		}
	}

	// Instance data type
	if (EditorNode.Instance.IsValid())
	{
		const UScriptStruct* InstanceStruct = EditorNode.Instance.GetScriptStruct();
		if (InstanceStruct)
		{
			Obj->SetStringField(TEXT("instance_type"), InstanceStruct->GetName());
		}
	}
	else if (EditorNode.InstanceObject)
	{
		Obj->SetStringField(TEXT("instance_type"), EditorNode.InstanceObject->GetClass()->GetName());
	}

	// ID
	Obj->SetStringField(TEXT("id"), EditorNode.ID.ToString());

	// Expression operand (for conditions: And/Or)
	if (EditorNode.ExpressionOperand == EStateTreeExpressionOperand::Or)
	{
		Obj->SetStringField(TEXT("operand"), TEXT("Or"));
	}
	else if (EditorNode.ExpressionIndent > 0 || EditorNode.ExpressionOperand == EStateTreeExpressionOperand::And)
	{
		Obj->SetStringField(TEXT("operand"), TEXT("And"));
	}

	if (EditorNode.ExpressionIndent > 0)
	{
		Obj->SetNumberField(TEXT("indent"), EditorNode.ExpressionIndent);
	}

	return Obj;
}

//------------------------------------------------------------------------------
// SerializeTransition — serialize a state transition
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_GetStateTreeInfo::SerializeTransition(
	const FStateTreeTransition& Transition) const
{
	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();

	// Trigger type
	Obj->SetStringField(TEXT("trigger"), TransitionTriggerToString(Transition.Trigger));

	// Target state
#if WITH_EDITORONLY_DATA
	if (Transition.State.Name != NAME_None)
	{
		Obj->SetStringField(TEXT("target_state"), Transition.State.Name.ToString());
	}
	if (Transition.State.LinkType != EStateTreeTransitionType::None)
	{
		FString LinkTypeStr;
		switch (Transition.State.LinkType)
		{
		case EStateTreeTransitionType::Succeeded:            LinkTypeStr = TEXT("Succeeded"); break;
		case EStateTreeTransitionType::Failed:               LinkTypeStr = TEXT("Failed"); break;
		case EStateTreeTransitionType::GotoState:            LinkTypeStr = TEXT("GotoState"); break;
		case EStateTreeTransitionType::Parent:               LinkTypeStr = TEXT("Parent"); break;
		case EStateTreeTransitionType::NextState:            LinkTypeStr = TEXT("NextState"); break;
		case EStateTreeTransitionType::NextSelectableState:  LinkTypeStr = TEXT("NextSelectableState"); break;
		case EStateTreeTransitionType::NextParent:           LinkTypeStr = TEXT("NextParent"); break;
		case EStateTreeTransitionType::NextSelectableParent: LinkTypeStr = TEXT("NextSelectableParent"); break;
		default:                                             LinkTypeStr = TEXT("Unknown"); break;
		}
		Obj->SetStringField(TEXT("transition_type"), LinkTypeStr);
	}
#endif

	// Priority
	Obj->SetStringField(TEXT("priority"), TransitionPriorityToString(Transition.Priority));

	// Required event
	if (Transition.RequiredEvent.IsValid())
	{
		TSharedPtr<FJsonObject> EventObj = MakeShared<FJsonObject>();
		if (Transition.RequiredEvent.Tag.IsValid())
		{
			EventObj->SetStringField(TEXT("tag"), Transition.RequiredEvent.Tag.ToString());
		}
		if (Transition.RequiredEvent.PayloadStruct)
		{
			EventObj->SetStringField(TEXT("payload_type"), Transition.RequiredEvent.PayloadStruct->GetName());
		}
		Obj->SetObjectField(TEXT("event"), EventObj);
	}

	// Delay
	if (Transition.bDelayTransition)
	{
		Obj->SetNumberField(TEXT("delay"), Transition.DelayDuration);
		if (Transition.DelayRandomVariance > 0.0f)
		{
			Obj->SetNumberField(TEXT("delay_random_variance"), Transition.DelayRandomVariance);
		}
	}

	// Enabled
	if (!Transition.bTransitionEnabled)
	{
		Obj->SetBoolField(TEXT("enabled"), false);
	}

	// Conditions
	if (Transition.Conditions.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> ConditionsArray;
		for (const FStateTreeEditorNode& Condition : Transition.Conditions)
		{
			ConditionsArray.Add(MakeShared<FJsonValueObject>(SerializeEditorNode(Condition)));
		}
		Obj->SetArrayField(TEXT("conditions"), ConditionsArray);
	}

	// ID
	Obj->SetStringField(TEXT("id"), Transition.ID.ToString());

	return Obj;
}
