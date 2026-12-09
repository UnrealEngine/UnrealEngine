// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "ExecutionManager.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"

#define UE_API EXECUTION_API

class IExecutionPhase;

struct FExecutionPhaseDependencies
{
	IExecutionPhase*			OuterPhase = nullptr;
	TArray<IExecutionPhase*>	RunBeforePhases;
	TArray<IExecutionPhase*>	RunAfterPhases;

	void Reset()
	{
		OuterPhase = nullptr;
		RunBeforePhases.Reset();
		RunAfterPhases.Reset();
	}
};

/**
* An execution window bounded by a Begin and an End node: content registered through the phase runs inside it.
* Phases chain through FExecutionPhaseDependencies, which only needs this surface, so leaf and composite phases mix.
* The head interfaces below implement their kind's API over GetBegin and GetName, so any phase deriving from them gets it.
*/
class IExecutionPhase : public IExecutionRegistrar
{
public:

	/**
	* Destroys a phase: unregisters its nodes (and sub phases), deletes it and sets Phase to nullptr; a no-op on nullptr, like delete.
	* Graph links to a stand alone phase belong to their registrant and must be unregistered before the phase.
	*
	* @param Phase The phase to be destroyed
	* @param Manager The manager to use for unregistration, leave to nullptr for the global one.
	*/
	template<typename PhaseType>
	static void Destroy(PhaseType*& Phase, FExecutionManager* Manager = nullptr)
	{
		if (!Phase)
		{
			return;
		}
		IExecutionPhase* Interface = Phase;
		Interface->UnregisterNodes(Manager ? *Manager : FExecutionManager::Get());
		delete Interface;
		Phase = nullptr;
	}

	virtual FUpdateConnectorWeak GetBegin() = 0;
	virtual FUpdateConnectorWeak GetEnd() = 0;

	// A stand alone phase's graph starts at its own continuation: nothing can be ordered ahead of it
	virtual bool IsStandAlone() const = 0;

	virtual FName GetName() const = 0;

protected:
	// Never deleted through the interface: Destroy releases the nodes first
	virtual ~IExecutionPhase() = default;

	// Releases the phase nodes, or a composite's sub phases (see Destroy)
	virtual void UnregisterNodes(FExecutionManager& Manager) = 0;
};

/**
* A leaf phase of the given head kind: a Begin and an End node bracket the window,
* and content registered through the phase is anchored between them.
* Begin is a sync node or, for continuation heads, the continuation node (see the head kinds below).
*/
template<typename HeadType>
class TExecutionPhase final : public HeadType::InterfaceType
{
public:

	/**
	* Creates a new phase
	*
	* @param Name The phase name for debugging purposes, also the entry continuation node name for continuation heads
	* @param Dependencies The set of dependent phases associated with this phase
	*
	* @return The phase which can be used to register various types of updates.
	*/
	[[nodiscard]] UE_API static TExecutionPhase* Create(FName Name, const FExecutionPhaseDependencies& Dependencies) requires (!HeadType::bStandAlone);

	/**
	* Creates a new stand alone phase; the kind takes no phase dependencies (see IStandAloneExecutionPhase).
	*
	* @param Name The phase name, also used for the entry continuation node
	*
	* @return The phase which can be used to register various types of updates.
	*/
	[[nodiscard]] UE_API static TExecutionPhase* Create(FName Name) requires (HeadType::bStandAlone);

	//~ Begin IExecutionRegistrar Interface
	[[nodiscard]] UE_API virtual FUpdateConnector RegisterSyncNode(FName InName, bool Signalable, const FUpdateDependencies& InDependencies = FUpdateDependencies()) override;
	using IExecutionRegistrar::RegisterFunction;
	[[nodiscard]] UE_API virtual FUpdateConnector RegisterFunction(FName InName, TExecuteFn Function, const FUpdateDependencies& InDependencies = FUpdateDependencies(), float Interval = 0.0f) override;
	[[nodiscard]] UE_API virtual FUpdateConnector RegisterObjectFunction(UObject* Object, TUObjectExecuteFn Function, const FUpdateDependencies& InDependencies = FUpdateDependencies(), float Interval = 0.0f, uint8 MaxThreadWidth = 1) override;
	// Anchored inside the window like any other content, unordered against it unless the dependencies say otherwise
	[[nodiscard]] UE_API virtual FUpdateConnector RegisterGraphLink(FName InName, const FUpdateConnector& LinkedContinuation, const FUpdateDependencies& InDependencies = FUpdateDependencies()) override;
	//~ End IExecutionRegistrar Interface

	//~ Begin IExecutionPhase Interface
	UE_API virtual FUpdateConnectorWeak GetBegin() override 
	{ 
		return BeginConnector; 
	}
	UE_API virtual FUpdateConnectorWeak GetEnd() override 
	{ 
		return EndConnector; 
	}
	UE_API virtual bool IsStandAlone() const override;
	UE_API virtual FName GetName() const override
	{
		return Name;
	}
	//~ End IExecutionPhase Interface

private:
	UE_NONCOPYABLE(TExecutionPhase)
	TExecutionPhase() = default;
	// Destruction goes through IExecutionPhase::Destroy so the phase nodes unregister first
	virtual ~TExecutionPhase() override = default;

	// @todo-ec : should we return phase handles and manage the phase objects internally? would avoid some object lifetime complications
	UE_API void InitializePhase(FName InName, const FExecutionPhaseDependencies& Dependencies);

	UE_API virtual void UnregisterNodes(FExecutionManager& Manager) override;

	UE_API FUpdateDependencies WindowDependencies(const FUpdateDependencies& InDependencies) const;

	FUpdateConnector	BeginConnector;
	FUpdateConnector	EndConnector;
	FName				Name;
};

/**
* A phase whose Begin node is a continuation instead of a regular sync node: when the containing graph
* reaches the phase, execution suspends and an external Continue runs the phase window.
*/
class IContinuableExecutionPhase : public IExecutionPhase
{
public:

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
	virtual ~IContinuableExecutionPhase() = default;
};

/**
* A phase whose graph starts at its own stand alone continuation: nothing can be ordered ahead of it,
* and it can be continued at any time in the frame, any number of times.
* Phases chained after it (RunAfterPhases) or nested inside it (OuterPhase) join its graph by design
* and are carried by its re-entry; signal propagation dependencies cross into other graphs without merging them.
* IExecutionRegistrar::RegisterGraphLink places auto-continue links to its Begin in other graphs, owned by their registrant;
* the links' ordering dependencies order the links inside their hosting graphs, never the stand alone graph's own nodes.
* Stand alone phases take no phase dependencies: their graph is only reachable through Continue and graph links.
*/
class IStandAloneExecutionPhase : public IContinuableExecutionPhase
{
public:

	/**
	* Defensively runs the phase graph inline, on demand, the way a graph link does when execution reaches it:
	* runs it when it can be entered (see CanBeContinued), otherwise leaves it alone, e.g. when asked from one
	* of the graph's own nodes. Unlike Continue, the frame's deferred signals are not delivered and no signaled
	* graph is flushed, so a node registered this frame keeps its signal for the next Execute; see FExecutionManager::RunStandAloneGraph.
	*
	* @param DT delta time of the current frame
	* @return true if the phase graph was run
	*/
	UE_API bool Run(float DT);

protected:
	virtual ~IStandAloneExecutionPhase() = default;
};

/**
* Head kinds: the interface a phase of the kind exposes and how its Begin node registers.
* Regular: Begin is a sync node, the window runs when the containing graph reaches it.
* Continuable: Begin is a continuation, the containing graph suspends there until Continue (see IContinuableExecutionPhase).
* Stand alone: Begin is a stand alone continuation, the phase owns its graph (see IStandAloneExecutionPhase).
*/
struct FRegularPhaseHead
{
	using InterfaceType = IExecutionPhase;
	static constexpr bool bContinuationBegin = false;
	static constexpr bool bStandAlone = false;
};

struct FContinuablePhaseHead
{
	using InterfaceType = IContinuableExecutionPhase;
	static constexpr bool bContinuationBegin = true;
	static constexpr bool bStandAlone = false;
};

struct FStandAlonePhaseHead
{
	using InterfaceType = IStandAloneExecutionPhase;
	static constexpr bool bContinuationBegin = true;
	static constexpr bool bStandAlone = true;
};

using FExecutionPhase = TExecutionPhase<FRegularPhaseHead>;
using FContinuableExecutionPhase = TExecutionPhase<FContinuablePhaseHead>;
using FStandAloneExecutionPhase = TExecutionPhase<FStandAlonePhaseHead>;

// Defined and instantiated for the three head kinds in ExecutionPhase.cpp; every member carries UE_API because extern template
// also suppresses the inline ones in importing modules, which clang then cannot find in the hidden-visibility dylib
extern template class TExecutionPhase<FRegularPhaseHead>;
extern template class TExecutionPhase<FContinuablePhaseHead>;
extern template class TExecutionPhase<FStandAlonePhaseHead>;

#undef UE_API
