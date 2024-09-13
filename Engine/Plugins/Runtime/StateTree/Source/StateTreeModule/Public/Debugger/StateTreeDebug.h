// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "StateTreeTypes.h"
#include "Templates/NotNull.h"

class UStateTree;
struct FStateTreeExecutionContext;

#if WITH_STATETREE_DEBUG

#define UE_STATETREE_DEBUG_NODE_ENTERSTATE(InExecutionContextPtr, InStateTree, InNodeIndex) ::UE::StateTree::Debug::FStateTreeDebug::NodeEnterState(*(InExecutionContextPtr), ::UE::StateTree::Debug::FStateTreeDebug::FNodeReference((InStateTree), (InNodeIndex)));
#define UE_STATETREE_DEBUG_NODE_EXITSTATE(InExecutionContextPtr, InStateTree, InNodeIndex) ::UE::StateTree::Debug::FStateTreeDebug::NodeExitState(*(InExecutionContextPtr), ::UE::StateTree::Debug::FStateTreeDebug::FNodeReference((InStateTree), (InNodeIndex)));

namespace UE::StateTree::Debug
{
class STATETREEMODULE_API FStateTreeDebug final
{
public:
	struct FNodeReference
	{
		FNodeReference(gsl::not_null<const UStateTree*> InStateTree, FStateTreeIndex16 InNodeIndex);
		gsl::not_null<const UStateTree*> StateTree;
		FStateTreeIndex16 Index;
	};
	
	static void NodeEnterState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node);
	static void NodeExitState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node);

public:
	struct FNodeDelegateArgs
	{
		FNodeReference Node;
		FGuid NodeId;
	};
	
	DECLARE_TS_MULTICAST_DELEGATE_TwoParams(FNodeDelegate, const FStateTreeExecutionContext& ExecutionContext, FNodeDelegateArgs Node);
	/**
	 * Debugging callback for when a node activates.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FNodeDelegate OnNodeEnterState_AnyThread;
	
	/**
	 * Debugging callback for when a node deactivates.
	 * @note The callback executes inside the StateTree logic.
	 * @note The StateTree can execute on any thread.
	 */
	static FNodeDelegate OnNodeExitState_AnyThread;
	
private:
	FStateTreeDebug() = default;
};

} //UE::StateTree::Debug

#else

#define UE_STATETREE_DEBUG_NODE_ENTERSTATE(...)
#define UE_STATETREE_DEBUG_NODE_EXITSTATE(...)

#endif // WITH_STATETREE_DEBUG
