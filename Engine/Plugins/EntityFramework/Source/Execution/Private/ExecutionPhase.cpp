// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExecutionPhase.h"

FExecutionPhase::FExecutionPhase()
{
}


// @todo-ec : should we return phase handles and manage the phase objects internally? would avoid some object lifetime complications
FExecutionPhase* FExecutionPhase::Create(FName Name, const FExecutionPhaseDependencies& Dependencies, bool bAllowExternalConnectors)
{
	FExecutionPhase* Phase = new FExecutionPhase();

	Phase->Name = Name;
	Phase->bAllowExternalConnectors = bAllowExternalConnectors;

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
		EndPhaseDeps.RunBefore.Add(PhaseDep->BeginConnector);
	}

	Phase->PhaseDependencies = Dependencies;
	
	Phase->BeginConnector = FExecutionManager::Get().RegisterSyncNode(FName(Name.ToString() + "_Begin"), false, BeginPhaseDeps);

	TArray<FUpdateConnectorWeak> RunAfter = MoveTemp(EndPhaseDeps.RunAfter);
	EndPhaseDeps.RunAfter.Add(Phase->BeginConnector);
	EndPhaseDeps.RunAfter.Append(RunAfter);

	Phase->EndConnector = FExecutionManager::Get().RegisterSyncNode(FName(Name.ToString() + "_End"), false, EndPhaseDeps);

	// @ec-todo!!! higher level validation before we try creating the connectors

	return Phase;		
}

void FExecutionPhase::Destroy(FExecutionPhase*& Phase, FExecutionManager* Manager)
{
	if (!Manager)
	{
		Manager =  &FExecutionManager::Get();
	}
	
	Manager->Unregister(Phase->BeginConnector);
	Manager->Unregister(Phase->EndConnector);

	delete Phase;
	Phase = nullptr;
}

void FExecutionPhase::InitDependencies(FUpdateDependencies& Dependencies)
{	
	Dependencies.RunAfter.Add(BeginConnector);
	Dependencies.RunBefore.Add(EndConnector);
}

FUpdateConnector FExecutionPhase::RegisterSyncNode(FName InName, bool Conditional, const FUpdateDependencies& InDependencies)
{
	FUpdateDependencies Dependencies = InDependencies;
	InitDependencies(Dependencies);

	return FExecutionManager::Get().RegisterSyncNode(InName, Conditional, Dependencies);
}

FUpdateConnector FExecutionPhase::RegisterFunction(TExecuteFn Function, const FUpdateDependencies& InDependencies, float Interval/* = 0.0f*/)
{
	FUpdateDependencies Dependencies = InDependencies;
	InitDependencies(Dependencies);

	return FExecutionManager::Get().RegisterFunction(FName(Name.ToString() + "_Function"), Function, Dependencies, Interval);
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
