// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "ExecutionManager.h"
#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "UObject/Object.h"

#define UE_API EXECUTION_API

class FExecutionPhase;

struct FExecutionPhaseDependencies
{
	FExecutionPhase*			OuterPhase = nullptr;
	TArray<FExecutionPhase*>	RunBeforePhases;
	TArray<FExecutionPhase*>	RunAfterPhases;

	void Reset()
	{
		OuterPhase = nullptr;
		RunBeforePhases.Reset();
		RunAfterPhases.Reset();
	}
};

class FExecutionPhase final
{
	FUpdateConnector BeginConnector;
	FUpdateConnector EndConnector;

	FName						Name;
	FExecutionPhaseDependencies	PhaseDependencies;

	bool						bAllowExternalConnectors;

	UE_API FExecutionPhase();
	UE_API void InitDependencies(FUpdateDependencies& Dependencies);
	UE_API bool ValidateNodesCanBeOrdered(FUpdateConnector& NodeA, FUpdateConnector& NodeB);	

public:

	/**
	* Creates a new Update Phase
	*
	* Note: Phases without outside node can be managed more efficiently. 
	*
	* @param Name The phase name for debugging purposes
	* @param Dependencies The set of dependent phases associated with this phase
	* @param bAllowExternalConnectors Wether we allow the phase update nodes to connect to outside nodes. 
	*
	* @return The phase which can be used to register various types of updates. 
	*/
	[[nodiscard]] static UE_API FExecutionPhase* Create(FName Name, const FExecutionPhaseDependencies& Dependencies, bool bAllowExternalConnectors);

	/**
	* Destroys an Update Phase. Sets Phase pointer to nullptr afterwards.
	*
	* @param Phase The phase to be destroyed	
	* @param Manager The manager to use for unregistration, leave to nullptr. 
	*/
	static UE_API void Destroy(FExecutionPhase*& Phase, FExecutionManager* Manager = nullptr);
	
	/**
	* Creates and adds a sync node in the phase
	*
	* Sync nodes have no callbacks, but can be conditional (must be signaled manually) and can
	* be used as dependencies.
	*
	* @param Name The name of the node for debugging purposes
	* @param Conditional Indicates this node (and nodes exclusively conditionnal on this node) are must be signaled manually
	* @param Dependencies The set of dependent nodes associated with this node
	*
	* @return The connector that can be used to setup dependencies & unregister the update
	*/
	[[nodiscard]] UE_API FUpdateConnector RegisterSyncNode(FName Name, bool Conditional, const FUpdateDependencies& Dependencies = FUpdateDependencies());


	/**
	 * Creates and adds a function node in the phase.
	 *
	 * Function nodes are invoked depending on their dependencies and their interval.
	 *
	 * @param Function The function to call
	 * @param Dependencies The set of dependent nodes associated with this node
	 * @param Interval The interval at which the function will be called.
	 *
	 * @return The connector that can be used to setup dependencies & unregister the update
	 */
	[[nodiscard]] UE_API FUpdateConnector RegisterFunction(TExecuteFn Function, const FUpdateDependencies& Dependencies = FUpdateDependencies(), float Interval = 0.0f);


	/**
	 * Creates and adds an object delegate node in the phase.
	 *
	 * Object nodes are invoked depending on their dependencies and their interval, but have batching/multithreading behaviors that
	 * differentiate them from function nodes. All registrations which only differ by their object are merged together in a single node
	 * in the graph and are managed as a single unit. The invocation of the update is then batched and can go (occur on multiple threads)
	 * wide depending on the specific desired behavior.
	 *
	 * Due to this merging behavior, Object updates can't be modified by RunAfter/RunBefore post registration.
	 * @todo-ec Note: this behavior is still tentative, could be supported by making the connector use a handle to the node and support
	 * merging/unmerging of nodes at the handle level, the cost of this is mostly incurred at the memory level.
	 *
	 *
	 * @param Object The object on which to invoke the function
	 * @param Function the delegate to invoke
	 * @param Dependencies The set of dependent nodes associated with this node
	 * @param Interval The interval at which the function will be called.
	 * @param MaxThreadWidth The maximum number of threads who can concurrently invoke this function on a list of objects.
	 *
	 * @return The connector that can be used to setup dependencies & unregister the update
	 */
	template <typename UserClass>
	[[nodiscard]] FUpdateConnector RegisterObject(UserClass* Object,
		typename TMemFunPtrType<false, typename TEnableIf<TIsDerivedFrom<UserClass, UObject>::IsDerived, UserClass>::Type, void(float)>::Type Function,
		const FUpdateDependencies& Dependencies, float Interval = 0.0f, uint8 MaxThreadWidth = 1)
	{
		return RegisterObjectFunction(Object, (TUObjectExecuteFn)Function, Dependencies, Interval, MaxThreadWidth);
	}

	/** Non-templated version of above to handle implementation */
	[[nodiscard]] UE_API FUpdateConnector RegisterObjectFunction(UObject* Object, TUObjectExecuteFn Function, const FUpdateDependencies& Dependencies = FUpdateDependencies(), float Interval = 0.0f, uint8 MaxThreadWidth = 1);

	/**
	 * Unregisters an update, it'll not be called anymore and all dependents are disconnected from it.
	 *
	 * @param Connector The connector that was returned from a registration.
	 */
	UE_API void Unregister(FUpdateConnector& Node);


	/**
	 * Modifies an update node so that it'll run after a specified node.
	 *
	 * @param Node The connector that'll be modified
	 * @param RunAfter The connector that node will run after
	 */
	UE_API void RunAfter(FUpdateConnector& Node, FUpdateConnector& RunAfter);

	/**
	 * Modifies an update node so that it'll run before a specified node.
	 *
	 * @param Node The connector that'll be modified
	 * @param RunBefore The connector that node will run before
	 */
	UE_API void RunBefore(FUpdateConnector& Node, FUpdateConnector& RunBefore);

	FUpdateConnectorWeak GetBegin() { return BeginConnector; }
	FUpdateConnectorWeak GetEnd() { return EndConnector; }
};

#undef UE_API
