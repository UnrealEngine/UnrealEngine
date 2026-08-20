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

class FExecutionPhase
{
public:

	/**
	* Creates a new Update Phase
	*
	* Note: Phases without outside node can be managed more efficiently. 
	*
	* @param Name The phase name for debugging purposes
	* @param Dependencies The set of dependent phases associated with this phase
	* @param bAllowExternalConnectors Whether we allow the phase update nodes to connect to outside nodes. 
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
	template<typename PhaseType>
	static void Destroy(PhaseType*& Phase, FExecutionManager* Manager = nullptr)
	{
		DestroyInternal(Phase, Manager);
		Phase = nullptr;
	}

	/**
	* Creates and adds a sync node in the phase
	*
	* Sync nodes have no callbacks, but can be signalable (must be signaled manually) and can
	* be used as dependencies.
	*
	* @param Name The name of the node for debugging purposes
	* @param Signalable Indicates this node (and nodes exclusively gated on this node) must be signaled manually
	* @param Dependencies The set of dependent nodes associated with this node
	*
	* @return The connector that can be used to setup dependencies & unregister the update
	*/
	[[nodiscard]] UE_API FUpdateConnector RegisterSyncNode(FName Name, bool Signalable, const FUpdateDependencies& Dependencies = FUpdateDependencies());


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

	/**
	 * Advanced: content registered into the phase afterwards runs after this connector in addition
	 * to the phase Begin (the Begin anchor is kept so content stays inside the window if the
	 * connector's node is later unregistered). Used by stand alone phase entry links (see
	 * FStandAloneExecutionPhase::ScheduleAtEntryOf).
	 */
	UE_API void SetWindowStartConnector(const FUpdateConnector& Connector);

	FUpdateConnectorWeak GetBegin() { return BeginConnector; }
	FUpdateConnectorWeak GetEnd() { return EndConnector; }

	// A stand alone phase's graph starts at its own continuation: nothing can be ordered ahead of it
	bool IsStandAlone() const { return bStandAlonePhase; }

	// Whether any window content was registered through this phase (see ScheduleAtEntryOf ordering)
	bool HasRegisteredWindowContent() const { return bHasWindowContent; }

protected:
	FUpdateConnector BeginConnector;
	FUpdateConnector EndConnector;
	// When active, phase updates anchor after this connector in addition to Begin (see SetWindowStartConnector)
	FUpdateConnectorWeak WindowStartConnector;

	FName						Name;
	FExecutionPhaseDependencies	PhaseDependencies;

	bool						bAllowExternalConnectors = false;
	bool						bStandAlonePhase = false;
	bool						bHasWindowContent = false;

	UE_API FExecutionPhase();
	virtual ~FExecutionPhase() = default;
	UE_API void InitializePhase(FName InName, const FExecutionPhaseDependencies& Dependencies, bool bInAllowExternalConnectors, bool bContinuationBegin, bool bStandAlone);
	UE_API virtual void UnregisterNodes(FExecutionManager* Manager);
	UE_API void InitDependencies(FUpdateDependencies& Dependencies);
	UE_API bool ValidateNodesCanBeOrdered(FUpdateConnector& NodeA, FUpdateConnector& NodeB);

	static UE_API void DestroyInternal(FExecutionPhase* Phase, FExecutionManager* Manager);
};

/**
* A phase whose entry node is a continuation instead of a regular sync node: when the containing graph
* reaches the phase, execution suspends and an external Continue runs the phase window.
*/
class FContinuableExecutionPhase : public FExecutionPhase
{
public:

	/**
	* Creates a new continuable Update Phase (see class comment).
	*
	* @param Name The phase name, also used for the entry continuation node
	* @param Dependencies The set of dependent phases associated with this phase
	* @param bAllowExternalConnectors Whether we allow the phase update nodes to connect to outside nodes.
	*
	* @return The phase which can be used to register various types of updates.
	*/
	[[nodiscard]] static UE_API FContinuableExecutionPhase* Create(FName Name, const FExecutionPhaseDependencies& Dependencies, bool bAllowExternalConnectors);

	/**
	* Defensively continues the phase: runs the window if the graph is suspended on (or, for stand
	* alone phases, can be entered at) the phase continuation, otherwise checks the phase is empty.
	*
	* @param DT delta time of the current frame
	* @return true if the phase window was run
	*/
	UE_API bool Continue(float DT);

	/** See FExecutionManager::CanBeContinued */
	UE_API bool CanBeContinued();

	/** See FExecutionManager::ContinuationIsEmpty */
	UE_API bool ContinuationIsEmpty();

protected:
	UE_API FContinuableExecutionPhase();
	// Destruction goes through FExecutionPhase::Destroy so the phase nodes unregister first
	virtual ~FContinuableExecutionPhase() = default;
};

/**
* A phase whose graph starts at its own stand alone continuation: nothing can be ordered ahead of
* it, and it can be continued at any time in the frame, any number of times. Phases chained after
* it (RunAfterPhases) or nested inside it (OuterPhase) join its graph by design and are carried by
* its re-entry; signal propagation dependencies cross into other graphs without merging them.
* Scheduling (Schedule/ScheduleBetween/ScheduleAtEntryOf) places auto-continue link nodes in other
* graphs that run it automatically when their execution reaches them; the links' ordering
* dependencies order the links inside their hosting graphs, never the stand alone graph's own
* nodes.
*/
class FStandAloneExecutionPhase final : public FContinuableExecutionPhase
{
public:

	/**
	* Creates a new stand alone Update Phase (see class comment). Stand alone phases take no phase
	* dependencies: their graph is only reachable through Continue and graph links.
	*
	* @param Name The phase name, also used for the entry continuation node
	* @param bAllowExternalConnectors Whether we allow the phase update nodes to connect to outside nodes.
	*
	* @return The phase which can be used to register various types of updates.
	*/
	[[nodiscard]] static UE_API FStandAloneExecutionPhase* Create(FName Name, bool bAllowExternalConnectors);

	/**
	* Schedules this phase at the point described by the given dependencies: an auto-continue link node
	* is registered there (in any graph) and this phase's graph is run inline when execution reaches it.
	*
	* @param LinkName The name of the link node for debugging purposes
	* @param Dependencies The set of dependent nodes placing the link node
	*/
	UE_API void Schedule(FName LinkName, const FUpdateDependencies& Dependencies);

	/**
	* Schedules this phase between two phases: right after AfterPhase's window, before BeforePhase begins.
	* BeforePhase must not be a stand alone phase (nothing can be ordered ahead of its continuation).
	* A stand alone AfterPhase is only valid when BeforePhase already belongs to that phase's chain:
	* the link's ordering edges merge the graphs involved, and a merge that brings foreign head nodes
	* into a stand alone graph fails the stand-alone-first validation at the next rebuild.
	*
	* @param AfterPhase The phase whose window end places the link
	* @param BeforePhase The phase the link must run before
	*/
	UE_API void ScheduleBetween(FExecutionPhase& AfterPhase, FExecutionPhase& BeforePhase);

	/**
	* Schedules this phase at the entry of the given phase's window. Content registered into that phase
	* afterwards runs after the link - schedule at entry before registering the window content.
	*
	* @param Phase The phase hosting the link at its window entry
	*/
	UE_API void ScheduleAtEntryOf(FExecutionPhase& Phase);

protected:
	// Auto-continue links to this phase, owned by the phase and unregistered with it
	TArray<FUpdateConnector> Links;

	UE_API FStandAloneExecutionPhase();
	// Destruction goes through FExecutionPhase::Destroy so the phase nodes and links unregister first
	virtual ~FStandAloneExecutionPhase() = default;
	UE_API virtual void UnregisterNodes(FExecutionManager* Manager) override;
};

#undef UE_API
