// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "StateTreeTypes.h"
#include "Templates/NotNull.h"

class UStateTree;
struct FStateTreeEventQueueExecutionContext;
struct FStateTreeExecutionContext;

#if WITH_STATETREE_DEBUG

#define UE_STATETREE_DEBUG_CONDITION_ENTER_STATE(InExecutionContextPtr, InStateTree, InNodeIndex) ::UE::StateTree::Debug::FStateTreeDebug::ConditionEnterState(*(InExecutionContextPtr), ::UE::StateTree::Debug::FStateTreeDebug::FNodeReference((InStateTree), FStateTreeIndex16(InNodeIndex)))
#define UE_STATETREE_DEBUG_CONDITION_TEST_CONDITION(InExecutionContextPtr, InStateTree, InNodeIndex) ::UE::StateTree::Debug::FStateTreeDebug::ConditionTest(*(InExecutionContextPtr), ::UE::StateTree::Debug::FStateTreeDebug::FNodeReference((InStateTree), FStateTreeIndex16(InNodeIndex)))
#define UE_STATETREE_DEBUG_CONDITION_EXIT_STATE(InExecutionContextPtr, InStateTree, InNodeIndex) ::UE::StateTree::Debug::FStateTreeDebug::ConditionExitState(*(InExecutionContextPtr), ::UE::StateTree::Debug::FStateTreeDebug::FNodeReference((InStateTree), FStateTreeIndex16(InNodeIndex)))

#define UE_STATETREE_DEBUG_EVALUATOR_ENTER_TREE(InExecutionContextPtr, InStateTree, InNodeIndex) ::UE::StateTree::Debug::FStateTreeDebug::EvaluatorEnterTree(*(InExecutionContextPtr), ::UE::StateTree::Debug::FStateTreeDebug::FNodeReference((InStateTree), FStateTreeIndex16(InNodeIndex)))
#define UE_STATETREE_DEBUG_EVALUATOR_TICK(InExecutionContextPtr, InStateTree, InNodeIndex) ::UE::StateTree::Debug::FStateTreeDebug::EvaluatorTick(*(InExecutionContextPtr), ::UE::StateTree::Debug::FStateTreeDebug::FNodeReference((InStateTree), FStateTreeIndex16(InNodeIndex)))
#define UE_STATETREE_DEBUG_EVALUATOR_EXIT_TREE(InExecutionContextPtr, InStateTree, InNodeIndex) ::UE::StateTree::Debug::FStateTreeDebug::EvaluatorExitTree(*(InExecutionContextPtr), ::UE::StateTree::Debug::FStateTreeDebug::FNodeReference((InStateTree), FStateTreeIndex16(InNodeIndex)))

#define UE_STATETREE_DEBUG_TASK_ENTER_STATE(InExecutionContextPtr, InStateTree, InNodeIndex) ::UE::StateTree::Debug::FStateTreeDebug::TaskEnterState(*(InExecutionContextPtr), ::UE::StateTree::Debug::FStateTreeDebug::FNodeReference((InStateTree), FStateTreeIndex16(InNodeIndex)))
#define UE_STATETREE_DEBUG_TASK_TICK(InExecutionContextPtr, InStateTree, InNodeIndex) ::UE::StateTree::Debug::FStateTreeDebug::TaskTick(*(InExecutionContextPtr), ::UE::StateTree::Debug::FStateTreeDebug::FNodeReference((InStateTree), FStateTreeIndex16(InNodeIndex)))
#define UE_STATETREE_DEBUG_TASK_EXIT_STATE(InExecutionContextPtr, InStateTree, InNodeIndex) ::UE::StateTree::Debug::FStateTreeDebug::TaskExitState(*(InExecutionContextPtr), ::UE::StateTree::Debug::FStateTreeDebug::FNodeReference((InStateTree), FStateTreeIndex16(InNodeIndex)))

#define UE_STATETREE_DEBUG_SEND_EVENT(InExecutionContextPtr, InStateTree, InTag, InPayload, InOrigin) ::UE::StateTree::Debug::FStateTreeDebug::EventSent(*(InExecutionContextPtr), InStateTree, InTag, InPayload, InOrigin)

namespace UE::StateTree::Debug
{
class STATETREEMODULE_API FStateTreeDebug final
{
public:
	struct FNodeReference
	{
		explicit FNodeReference(gsl::not_null<const UStateTree*> InStateTree, FStateTreeIndex16 InNodeIndex);
		gsl::not_null<const UStateTree*> StateTree;
		FStateTreeIndex16 Index;
	};

	static void ConditionEnterState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node);
	static void ConditionTest(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node);
	static void ConditionExitState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node);

	static void EvaluatorEnterTree(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node);
	static void EvaluatorTick(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node);
	static void EvaluatorExitTree(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node);

	static void TaskEnterState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node);
	static void TaskTick(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node);
	static void TaskExitState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node);

	static void EventSent(const FStateTreeEventQueueExecutionContext& ExecutionContext, gsl::not_null<const UStateTree*> StateTree, FGameplayTag Tag, FConstStructView Payload, FName Origin);

public:
	struct FNodeDelegateArgs
	{
		FNodeReference Node;
		FGuid NodeId;
	};

	DECLARE_TS_MULTICAST_DELEGATE_TwoParams(FNodeDelegate, const FStateTreeExecutionContext& ExecutionContext, FNodeDelegateArgs Node);

	/**
	 * Debugging callback for when a condition activates.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FNodeDelegate OnConditionEnterState_AnyThread;

	/**
	 * Debugging callback for before a condition is tested.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FNodeDelegate OnTestCondition_AnyThread;

	/**
	 * Debugging callback for when a condition deactivates.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FNodeDelegate OnConditionExitState_AnyThread;

	/**
	 * Debugging callback for when a evaluator activates.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FNodeDelegate OnEvaluatorEnterTree_AnyThread;

	/**
	 * Debugging callback for before an evaluator ticks.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FNodeDelegate OnTickEvaluator_AnyThread;

	/**
	 * Debugging callback for when a evaluator deactivates.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FNodeDelegate OnEvaluatorExitTree_AnyThread;

	/**
	 * Debugging callback for when a task activates.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FNodeDelegate OnTaskEnterState_AnyThread;

	/**
	 * Debugging callback executed before a task ticks.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FNodeDelegate OnTickTask_AnyThread;

	/**
	 * Debugging callback for when a task deactivates.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FNodeDelegate OnTaskExitState_AnyThread;

public:
	struct FEventSentDelegateArgs
	{
		gsl::not_null<const UStateTree*> StateTree;
		FGameplayTag Tag;
		FConstStructView Payload;
		FName Origin;
	};

	DECLARE_TS_MULTICAST_DELEGATE_TwoParams(FEventSentDelegate, const FStateTreeEventQueueExecutionContext& ExecutionContext, const FEventSentDelegateArgs& EventSentArgs);

	/**
	 * Debugging callback for when an event is sent.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FEventSentDelegate OnEventSent_AnyThread;
	
private:
	FStateTreeDebug() = default;
};

} //UE::StateTree::Debug

#else

#define UE_STATETREE_DEBUG_CONDITION_ENTER_STATE(...)
#define UE_STATETREE_DEBUG_CONDITION_TEST_CONDITION(...)
#define UE_STATETREE_DEBUG_CONDITION_EXIT_STATE(...)

#define UE_STATETREE_DEBUG_EVALUATOR_ENTER_TREE(...)
#define UE_STATETREE_DEBUG_EVALUATOR_TICK(...)
#define UE_STATETREE_DEBUG_EVALUATOR_EXIT_TREE(...)

#define UE_STATETREE_DEBUG_TASK_ENTER_STATE(...)
#define UE_STATETREE_DEBUG_TASK_TICK(...)
#define UE_STATETREE_DEBUG_TASK_EXIT_STATE(...)

#define UE_STATETREE_DEBUG_SEND_EVENT(...)

#endif // WITH_STATETREE_DEBUG
