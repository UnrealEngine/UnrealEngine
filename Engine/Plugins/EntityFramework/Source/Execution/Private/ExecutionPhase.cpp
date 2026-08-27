// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExecutionPhase.h"

FExecutionPhase::FExecutionPhase()
{
}


// @todo-ec : should we return phase handles and manage the phase objects internally? would avoid some object lifetime complications
FExecutionPhase* FExecutionPhase::Create(FName Name, const FExecutionPhaseDependencies& Dependencies, bool bAllowExternalConnectors)
{
	FExecutionPhase* Phase = new FExecutionPhase();
	Phase->InitializePhase(Name, Dependencies, bAllowExternalConnectors, /*bContinuationBegin*/false, /*bStandAlone*/false);
	return Phase;
}

void FExecutionPhase::InitializePhase(FName InName, const FExecutionPhaseDependencies& Dependencies, bool bInAllowExternalConnectors, bool bContinuationBegin, bool bStandAlone)
{
	Name = InName;
	bAllowExternalConnectors = bInAllowExternalConnectors;

	FUpdateDependencies	BeginPhaseDeps;
	FUpdateDependencies	EndPhaseDeps;

	if (Dependencies.OuterPhase)
	{
		BeginPhaseDeps.RunAfter.Add(Dependencies.OuterPhase->BeginConnector);
		EndPhaseDeps.RunBefore.Add(Dependencies.OuterPhase->EndConnector);
	}

	for (FExecutionPhase* PhaseDep : Dependencies.RunAfterPhases)
	{
		BeginPhaseDeps.RunAfter.Add(PhaseDep->EndConnector);
	}

	for (FExecutionPhase* PhaseDep : Dependencies.RunBeforePhases)
	{
		// Nothing can be ordered ahead of a stand alone continuation
		checkf(!PhaseDep->IsStandAlone(), TEXT("Phase '%s' cannot run before a stand alone phase"), *InName.ToString());
		EndPhaseDeps.RunBefore.Add(PhaseDep->BeginConnector);
	}

	PhaseDependencies = Dependencies;
	bStandAlonePhase = bStandAlone;

	if (bContinuationBegin)
	{
		// The phase entry is a continuation node: execution suspends when the containing graph reaches
		// the phase (or, for stand alone phases, the graph can be entered here at any time) and
		// Continue runs the phase window
		BeginConnector = FExecutionManager::Get().RegisterContinuation(InName, BeginPhaseDeps, bStandAlone);
	}
	else
	{
		BeginConnector = FExecutionManager::Get().RegisterSyncNode(FName(InName.ToString() + "_Begin"), false, BeginPhaseDeps);
	}

	TArray<FUpdateConnectorWeak> RunAfter = MoveTemp(EndPhaseDeps.RunAfter);
	EndPhaseDeps.RunAfter.Add(BeginConnector);
	EndPhaseDeps.RunAfter.Append(RunAfter);

	EndConnector = FExecutionManager::Get().RegisterSyncNode(FName(InName.ToString() + "_End"), false, EndPhaseDeps);

	// @ec-todo!!! higher level validation before we try creating the connectors
}

void FExecutionPhase::DestroyInternal(FExecutionPhase* Phase, FExecutionManager* Manager)
{
	if (!Manager)
	{
		Manager =  &FExecutionManager::Get();
	}

	Phase->UnregisterNodes(Manager);

	delete Phase;
}

void FExecutionPhase::UnregisterNodes(FExecutionManager* Manager)
{
	Manager->Unregister(BeginConnector);
	Manager->Unregister(EndConnector);
}

void FExecutionPhase::InitDependencies(FUpdateDependencies& Dependencies)
{
	// Content anchors to Begin and, when an entry link is active, to the link as well so the
	// linked stand alone graph runs first at the window entry. The Begin anchor keeps content
	// inside the window across the link's unregistration; IsActive skips an anchor whose link
	// node was released and possibly recycled.
	Dependencies.RunAfter.Add(BeginConnector);
	if (WindowStartConnector.IsActive())
	{
		Dependencies.RunAfter.Add(WindowStartConnector);
	}

	Dependencies.RunBefore.Add(EndConnector);

	bHasWindowContent = true;
}

void FExecutionPhase::SetWindowStartConnector(const FUpdateConnector& Connector)
{
	checkf(!WindowStartConnector.IsActive(), TEXT("Phase '%s' already has a window start anchor"), *Name.ToString());
	WindowStartConnector = Connector;
}

FUpdateConnector FExecutionPhase::RegisterSyncNode(FName InName, bool Signalable, const FUpdateDependencies& InDependencies)
{
	FUpdateDependencies Dependencies = InDependencies;
	InitDependencies(Dependencies);

	return FExecutionManager::Get().RegisterSyncNode(InName, Signalable, Dependencies);
}

FUpdateConnector FExecutionPhase::RegisterFunction(FName InName, TExecuteFn Function, const FUpdateDependencies& InDependencies, float Interval/* = 0.0f*/)
{
	FUpdateDependencies Dependencies = InDependencies;
	InitDependencies(Dependencies);

	const FName NodeName = InName.IsNone() ? FName(Name.ToString() + "_Function") : InName;
	return FExecutionManager::Get().RegisterFunction(NodeName, MoveTemp(Function), Dependencies, Interval);
}

FUpdateConnector FExecutionPhase::RegisterObjectFunction(UObject* Object, TUObjectExecuteFn Function, const FUpdateDependencies& InDependencies /*= FUpdateDependencies()*/, float Interval/* = 0.0f*/, uint8 MaxThreadWidth/* = 1*/)
{
	FUpdateDependencies Dependencies = InDependencies;	
	InitDependencies(Dependencies);

	return FExecutionManager::Get().RegisterObjectFunction(Object, Function, Dependencies, Interval, MaxThreadWidth);
}

// Return true if nodes an be ordered this way without breaking phase constraints
bool FExecutionPhase::ValidateNodesCanBeOrdered(FUpdateConnector& BeforeNode, FUpdateConnector& AfterNode)
{
	//@todo-ec : implement
	return true;
}

void FExecutionPhase::RunAfter(FUpdateConnector& Node, FUpdateConnector& RunAfter)
{
	if (ValidateNodesCanBeOrdered(RunAfter, Node))
	{
		FExecutionManager::Get().RunAfter(Node, RunAfter);
	}
}

void FExecutionPhase::RunBefore(FUpdateConnector& Node, FUpdateConnector& RunBefore)
{
	if (ValidateNodesCanBeOrdered(RunBefore, Node))
	{
		FExecutionManager::Get().RunBefore(Node, RunBefore);
	}
}

void FExecutionPhase::Unregister(FUpdateConnector& Connector)
{
	FExecutionManager::Get().Unregister(Connector);
}

//----------------------------------------------------------------------//
// FContinuableExecutionPhase
//----------------------------------------------------------------------//

FContinuableExecutionPhase::FContinuableExecutionPhase()
{
}

FContinuableExecutionPhase* FContinuableExecutionPhase::Create(FName Name, const FExecutionPhaseDependencies& Dependencies, bool bAllowExternalConnectors)
{
	FContinuableExecutionPhase* Phase = new FContinuableExecutionPhase();
	Phase->InitializePhase(Name, Dependencies, bAllowExternalConnectors, /*bContinuationBegin*/true, /*bStandAlone*/false);
	return Phase;
}

bool FContinuableExecutionPhase::Continue(float DT)
{
	// This defensive setup will be removed once we decide what to do with Worlds being manually ticked outside of BeginFrame/EndFrame.
	FExecutionManager& ExecutionManager = FExecutionManager::Get();
	if (ExecutionManager.CanBeContinued(BeginConnector))
	{
		ExecutionManager.Continue(BeginConnector, DT);
		return true;
	}

	checkf(ExecutionManager.ContinuationIsEmpty(BeginConnector), TEXT("Execution phase '%s' can't be continued (its graph is suspended elsewhere, or already completed without a stand alone entry) and can't be skipped over since its window has updates to run."), *Name.ToString());
	return false;
}

bool FContinuableExecutionPhase::CanBeContinued()
{
	return FExecutionManager::Get().CanBeContinued(BeginConnector);
}

bool FContinuableExecutionPhase::ContinuationIsEmpty()
{
	return FExecutionManager::Get().ContinuationIsEmpty(BeginConnector);
}

//----------------------------------------------------------------------//
// FStandAloneExecutionPhase
//----------------------------------------------------------------------//

FStandAloneExecutionPhase::FStandAloneExecutionPhase()
{
}

FStandAloneExecutionPhase* FStandAloneExecutionPhase::Create(FName Name, bool bAllowExternalConnectors)
{
	FStandAloneExecutionPhase* Phase = new FStandAloneExecutionPhase();
	// Stand alone: no phase dependencies, the phase lives in its own graph
	Phase->InitializePhase(Name, FExecutionPhaseDependencies(), bAllowExternalConnectors, /*bContinuationBegin*/true, /*bStandAlone*/true);
	return Phase;
}

void FStandAloneExecutionPhase::UnregisterNodes(FExecutionManager* Manager)
{
	for (FUpdateConnector& Link : Links)
	{
		Manager->Unregister(Link);
	}
	Links.Empty();

	FExecutionPhase::UnregisterNodes(Manager);
}

// Move-assign into the array so the moved-from connector ends up disconnected
static FUpdateConnector& StoreLink(TArray<FUpdateConnector>& Links, FUpdateConnector&& Link)
{
	Links.AddDefaulted();
	Links.Last() = MoveTemp(Link);
	return Links.Last();
}

void FStandAloneExecutionPhase::Schedule(FName LinkName, const FUpdateDependencies& Dependencies)
{
	StoreLink(Links, FExecutionManager::Get().RegisterGraphLink(LinkName, BeginConnector, Dependencies));
}

void FStandAloneExecutionPhase::ScheduleBetween(FExecutionPhase& AfterPhase, FExecutionPhase& BeforePhase)
{
	// A stand alone BeforePhase starts at its own continuation and nothing can be ordered ahead
	// of it; refuse here rather than in the manager's dependency resolve, far from this call
	checkf(!BeforePhase.IsStandAlone(), TEXT("ScheduleBetween: cannot schedule '%s' before a stand alone phase"), *Name.ToString());

	FUpdateDependencies LinkDeps;
	LinkDeps.RunAfter.Add(AfterPhase.GetEnd());
	LinkDeps.RunBefore.Add(BeforePhase.GetBegin());

	Schedule(FName(Name.ToString() + TEXT("_Link")), LinkDeps);
}

void FStandAloneExecutionPhase::ScheduleAtEntryOf(FExecutionPhase& Phase)
{
	// The entry anchor applies only to content registered after it (see InitDependencies)
	checkf(!Phase.HasRegisteredWindowContent(), TEXT("ScheduleAtEntryOf: '%s' must be scheduled before any window content is registered into the host phase"), *Name.ToString());

	FUpdateDependencies LinkDeps;
	LinkDeps.RunAfter.Add(Phase.GetBegin());
	LinkDeps.RunBefore.Add(Phase.GetEnd());

	const FUpdateConnector& Link = StoreLink(Links, FExecutionManager::Get().RegisterGraphLink(FName(Name.ToString() + TEXT("_EntryLink")), BeginConnector, LinkDeps));
	Phase.SetWindowStartConnector(Link);
}
