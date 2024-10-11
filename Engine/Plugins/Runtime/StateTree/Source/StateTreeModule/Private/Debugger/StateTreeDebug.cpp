// Copyright Epic Games, Inc. All Rights Reserved.

#include "Debugger/StateTreeDebug.h"
#include "Debugger/StateTreeRuntimeValidationInstanceData.h"
#include "StateTreeExecutionContext.h"
#include "StateTreeInstanceData.h"

#if WITH_STATETREE_DEBUG

namespace UE::StateTree::Debug
{

FStateTreeDebug::FNodeDelegate FStateTreeDebug::OnConditionEnterState_AnyThread;
FStateTreeDebug::FNodeDelegate FStateTreeDebug::OnTestCondition_AnyThread;
FStateTreeDebug::FNodeDelegate FStateTreeDebug::OnConditionExitState_AnyThread;
FStateTreeDebug::FNodeDelegate FStateTreeDebug::OnEvaluatorEnterTree_AnyThread;
FStateTreeDebug::FNodeDelegate FStateTreeDebug::OnTickEvaluator_AnyThread;
FStateTreeDebug::FNodeDelegate FStateTreeDebug::OnEvaluatorExitTree_AnyThread;
FStateTreeDebug::FNodeDelegate FStateTreeDebug::OnTaskEnterState_AnyThread;
FStateTreeDebug::FNodeDelegate FStateTreeDebug::OnTickTask_AnyThread;
FStateTreeDebug::FNodeDelegate FStateTreeDebug::OnTaskExitState_AnyThread;
FStateTreeDebug::FEventSentDelegate FStateTreeDebug::OnEventSent_AnyThread;

FStateTreeDebug::FNodeReference::FNodeReference(gsl::not_null<const UStateTree*> InStateTree, FStateTreeIndex16 InNodeIndex)
	: StateTree(InStateTree)
	, Index(InNodeIndex)
{
}

namespace Private
{
void NodeEnter(const FStateTreeExecutionContext& ExecutionContext, FStateTreeDebug::FNodeReference Node, FStateTreeDebug::FNodeDelegate& Delegate)
{
	FStateTreeInstanceData* InstanceData = ExecutionContext.GetMutableInstanceData();
	FGuid NodeId = Node.StateTree->GetNodeIdFromIndex(Node.Index);
	if (ensure(NodeId.IsValid()))
	{
		if (FRuntimeValidationInstanceData* RuntimeValidation = InstanceData->GetRuntimeValidation().GetInstanceData())
		{
			RuntimeValidation->NodeEnterState(NodeId);
		}
		Delegate.Broadcast(ExecutionContext, FStateTreeDebug::FNodeDelegateArgs{ .Node = Node, .NodeId = NodeId });
	}
}

void NodeExit(const FStateTreeExecutionContext& ExecutionContext, FStateTreeDebug::FNodeReference Node, FStateTreeDebug::FNodeDelegate& Delegate)
{
	FStateTreeInstanceData* InstanceData = ExecutionContext.GetMutableInstanceData();
	FGuid NodeId = Node.StateTree->GetNodeIdFromIndex(Node.Index);
	if (ensure(NodeId.IsValid()))
	{
		if (FRuntimeValidationInstanceData* RuntimeValidation = InstanceData->GetRuntimeValidation().GetInstanceData())
		{
			RuntimeValidation->NodeExitState(NodeId);
		}
		Delegate.Broadcast(ExecutionContext, FStateTreeDebug::FNodeDelegateArgs{ .Node = Node, .NodeId = NodeId });
	}
}

void NodeTick(const FStateTreeExecutionContext& ExecutionContext, FStateTreeDebug::FNodeReference Node, FStateTreeDebug::FNodeDelegate& Delegate)
{
	FStateTreeInstanceData* InstanceData = ExecutionContext.GetMutableInstanceData();
	FGuid NodeId = Node.StateTree->GetNodeIdFromIndex(Node.Index);
	if (ensure(NodeId.IsValid()))
	{
		Delegate.Broadcast(ExecutionContext, FStateTreeDebug::FNodeDelegateArgs{ .Node = Node, .NodeId = NodeId });
	}
}
} //namespace Private

void FStateTreeDebug::ConditionEnterState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node)
{
	Private::NodeEnter(ExecutionContext, Node, OnConditionEnterState_AnyThread);
}

void FStateTreeDebug::ConditionTest(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node)
{
	Private::NodeTick(ExecutionContext, Node, OnTestCondition_AnyThread);
}

void FStateTreeDebug::ConditionExitState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node)
{
	Private::NodeExit(ExecutionContext, Node, OnConditionExitState_AnyThread);
}

void FStateTreeDebug::EvaluatorEnterTree(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node)
{
	Private::NodeEnter(ExecutionContext, Node, OnEvaluatorEnterTree_AnyThread);
}

void FStateTreeDebug::EvaluatorTick(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node)
{
	Private::NodeTick(ExecutionContext, Node, OnTickEvaluator_AnyThread);
}

void FStateTreeDebug::EvaluatorExitTree(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node)
{
	Private::NodeExit(ExecutionContext, Node, OnEvaluatorExitTree_AnyThread);
}

void FStateTreeDebug::TaskEnterState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node)
{
	Private::NodeEnter(ExecutionContext, Node, OnTaskEnterState_AnyThread);
}

void FStateTreeDebug::TaskTick(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node)
{
	Private::NodeTick(ExecutionContext, Node, OnTickTask_AnyThread);
}

void FStateTreeDebug::TaskExitState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node)
{
	Private::NodeExit(ExecutionContext, Node, OnTaskExitState_AnyThread);
}

void FStateTreeDebug::EventSent(const FStateTreeEventQueueExecutionContext& ExecutionContext, gsl::not_null<const UStateTree*> StateTree, FGameplayTag Tag, FConstStructView Payload, FName Origin)
{
	OnEventSent_AnyThread.Broadcast(ExecutionContext, FStateTreeDebug::FEventSentDelegateArgs{ .StateTree = StateTree, .Tag = Tag, .Payload = Payload, .Origin = Origin });
}

}//namespace UE::StateTree::Debug

#endif // WITH_STATETREE_DEBUG
