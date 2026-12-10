// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeSimulationUtils.h"

#include "StateTree.h"
#include "StateTreeEditorNode.h"
#include "StructUtils/StructView.h"

#define LOCTEXT_NAMESPACE "StateTreeSimulationUtils"

namespace UE::StateTree::Editor::Simulation
{

TArray<FCompactEventDesc> GatherActiveStateEvents(const TArrayView<const FActiveFrame> Frames)
{
	TArray<FCompactEventDesc> Events;

	for (const FActiveFrame& Frame : Frames)
	{
		const UStateTree* FrameStateTree = Frame.StateTree.Get();
		if (FrameStateTree == nullptr)
		{
			continue;
		}

		for (const FActiveState& ActiveState : Frame.ActiveStates)
		{
			const FCompactStateTreeState* State = FrameStateTree->GetStateFromHandle(ActiveState.StateHandle);
			if (State == nullptr || !State->bHasEventTriggerTransitions)
			{
				continue;
			}

			const int32 TransitionEnd = State->TransitionsBegin + State->TransitionsNum;
			for (int32 TransitionIndex = State->TransitionsBegin; TransitionIndex < TransitionEnd; ++TransitionIndex)
			{
				const FCompactStateTransition* Transition = FrameStateTree->GetTransitionFromIndex(FStateTreeIndex16(TransitionIndex));
				if (Transition == nullptr || !Transition->bTransitionEnabled)
				{
					continue;
				}

				if (!EnumHasAnyFlags(Transition->Trigger, EStateTreeTransitionTrigger::OnEvent) || !Transition->RequiredEvent.IsValid())
				{
					continue;
				}

				const FCompactEventDesc& RequiredEvent = Transition->RequiredEvent;
				const bool bAlreadyGathered = Events.ContainsByPredicate(
					[&RequiredEvent](const FCompactEventDesc& Existing)
					{
						return Existing.Tag == RequiredEvent.Tag && Existing.PayloadStruct == RequiredEvent.PayloadStruct;
					});
				if (!bAlreadyGathered)
				{
					Events.Add(RequiredEvent);
				}
			}
		}
	}

	return Events;
}

TArray<FActiveDelegateDispatcher> GatherActiveStateDelegateListeners(const TArrayView<const FActiveFrame> Frames)
{
	TArray<FActiveDelegateDispatcher> Dispatchers;

	for (const FActiveFrame& Frame : Frames)
	{
		const UStateTree* FrameStateTree = Frame.StateTree.Get();
		if (FrameStateTree == nullptr)
		{
			continue;
		}

		for (const FActiveState& ActiveState : Frame.ActiveStates)
		{
			const FCompactStateTreeState* State = FrameStateTree->GetStateFromHandle(ActiveState.StateHandle);
			if (State == nullptr || !State->bHasDelegateTriggerTransitions)
			{
				continue;
			}

			const int32 TransitionEnd = State->TransitionsBegin + State->TransitionsNum;
			for (int32 TransitionIndex = State->TransitionsBegin; TransitionIndex < TransitionEnd; ++TransitionIndex)
			{
				const FCompactStateTransition* Transition = FrameStateTree->GetTransitionFromIndex(FStateTreeIndex16(TransitionIndex));
				if (Transition == nullptr || !Transition->bTransitionEnabled)
				{
					continue;
				}

				if (EnumHasAnyFlags(Transition->Trigger, EStateTreeTransitionTrigger::OnDelegate) && Transition->RequiredDelegateDispatcher.IsValid())
				{
					FActiveDelegateDispatcher Dispatcher {
						.StateTree = TWeakObjectPtr<const UStateTree>(FrameStateTree),
						.DelegateDispatcher = Transition->RequiredDelegateDispatcher
					};
					Dispatchers.AddUnique(Dispatcher);
				}
			}
		}
	}

	return Dispatchers;
}

FString BuildStatePath(const UStateTree* StateTree, FStateTreeStateHandle Handle)
{
	TArray<FName, TInlineAllocator<8>> Names;
	FStateTreeStateHandle Current = Handle;
	while (Current.IsValid())
	{
		const FCompactStateTreeState* State = StateTree->GetStateFromHandle(Current);
		if (State == nullptr)
		{
			break;
		}
		Names.Add(State->Name);
		Current = State->Parent;
	}
	TStringBuilder<128> Path;
	for (int32 i = Names.Num() - 1; i >= 0; --i)
	{
		Path << Names[i];
		if (i > 0)
		{
			Path << TEXT("/");
		}
	}
	return FString(Path);
}

const UClass* GetDefaultInstanceObjectClass(TNotNull<const UStateTree*> StateTree, const FStateTreeNodeBase& NodeBase)
{
	if (!NodeBase.InstanceTemplateIndex.IsValid())
	{
		return nullptr;
	}

	const int32 TemplateIndex = NodeBase.InstanceTemplateIndex.Get();
	switch (NodeBase.InstanceDataHandle.GetSource())
	{
	case EStateTreeDataSourceType::GlobalInstanceDataObject:
	{
		const FStateTreeInstanceData& DefaultData = StateTree->GetDefaultInstanceData();
		if (DefaultData.IsValidIndex(TemplateIndex) && DefaultData.IsObject(TemplateIndex))
		{
			if (const UObject* Obj = DefaultData.GetObject(TemplateIndex))
			{
				return Obj->GetClass();
			}
		}
		break;
	}
	case EStateTreeDataSourceType::EvaluationScopeInstanceDataObject:
	{
		const UE::StateTree::InstanceData::FInstanceContainer& EvalScopeData = StateTree->GetDefaultEvaluationScopeInstanceData();
		if (EvalScopeData.IsValidIndex(TemplateIndex) && EvalScopeData.IsObject(TemplateIndex))
		{
			if (const UObject* Obj = EvalScopeData.GetObject(TemplateIndex))
			{
				return Obj->GetClass();
			}
		}
		break;
	}
	default:
		break;
	}

	return nullptr;
}

FText GetNodeName(const FActiveNode& Node)
{
	const UStateTree* StateTree = Node.StateTree.Get();
	if (StateTree == nullptr)
	{
		return FText::GetEmpty();
	}

	const FStateTreeIndex16 NodeIndex = StateTree->GetNodeIndexFromId(Node.NodeID);
	if (!NodeIndex.IsValid())
	{
		return FText::GetEmpty();
	}

	const FConstStructView NodeView = StateTree->GetNode(NodeIndex.AsInt32());
	const UClass* InstanceObjectClass = nullptr;
	if (const FStateTreeNodeBase* NodeBase = NodeView.GetPtr<FStateTreeNodeBase>())
	{
		InstanceObjectClass = GetDefaultInstanceObjectClass(StateTree, *NodeBase);
	}

	const FName Name = FStateTreeEditorNode::GetNodeName(NodeView, InstanceObjectClass);
	return Name.IsNone() ? FText::GetEmpty() : FText::FromName(Name);
}

FText GetPendingConditionDescription(const FActiveNode& Node)
{
	const UStateTree* StateTree = Node.StateTree.Get();
	if (StateTree == nullptr)
	{
		return FText::GetEmpty();
	}

	const FStateTreeIndex16 NodeIndex = StateTree->GetNodeIndexFromId(Node.NodeID);
	if (!NodeIndex.IsValid())
	{
		return FText::GetEmpty();
	}
	const int32 NodeIdx = NodeIndex.AsInt32();

	const FText NodeName = GetNodeName(Node);
	TConstArrayView<FCompactStateTreeState> States = StateTree->GetStates();

	for (int32 StateIdx = 0; StateIdx < States.Num(); ++StateIdx)
	{
		const FCompactStateTreeState& State = States[StateIdx];
		const FText StatePath = FText::FromString(BuildStatePath(StateTree, FStateTreeStateHandle(StateIdx)));

		// Enter conditions
		if (State.EnterConditionsNum > 0
			&& NodeIdx >= State.EnterConditionsBegin
			&& NodeIdx < State.EnterConditionsBegin + State.EnterConditionsNum)
		{
			const int32 LocalIndex = NodeIdx - State.EnterConditionsBegin;
			return FText::Format(LOCTEXT("EnterConditionDesc", "{0}: Condition {1}: {2}"),
				StatePath, FText::AsNumber(LocalIndex), NodeName);
		}

		// Transition conditions
		const int32 TransEnd = State.TransitionsBegin + State.TransitionsNum;
		for (int32 TransIdx = State.TransitionsBegin; TransIdx < TransEnd; ++TransIdx)
		{
			const FCompactStateTransition* Transition = StateTree->GetTransitionFromIndex(FStateTreeIndex16(TransIdx));
			if (Transition == nullptr || Transition->ConditionsNum == 0)
			{
				continue;
			}
			if (NodeIdx >= Transition->ConditionsBegin
				&& NodeIdx < Transition->ConditionsBegin + Transition->ConditionsNum)
			{
				const int32 LocalIndex = NodeIdx - Transition->ConditionsBegin;
				const FText TriggerName = StaticEnum<EStateTreeTransitionTrigger>()->GetDisplayValueAsText(Transition->Trigger);
				return FText::Format(LOCTEXT("TransitionConditionDesc", "{0}: {1}: Condition {2}: {3}"),
					StatePath, TriggerName, FText::AsNumber(LocalIndex), NodeName);
			}
		}
	}

	return NodeName;
}

} //namespace UE::StateTree::Editor::Simulation

#undef LOCTEXT_NAMESPACE
