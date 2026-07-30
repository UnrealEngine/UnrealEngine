// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExecutionManager.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Misc/HashBuilder.h"
#include "Containers/BitArray.h"
#include "Templates/NonNullPointer.h"
#include "Algo/RemoveIf.h"
#include "HAL/FileManager.h"

#if !UE_EXECUTION_NODES_NAMES
const FString& FUpdateNodeBase::GetName() const
{
	static FString Empty;
	return Empty;
}
#endif

static int32 GDumpExecutionGraphs = 0;
static FAutoConsoleVariableRef CVarDumpExecutionGraphs(
	TEXT("EntityFrameWork.Execution.DumpGraphs"),
	GDumpExecutionGraphs,
	TEXT("Force a dump of the execution graph when it's updated."),
	ECVF_Default);

static int32 GDumpExecutionGraphsOnCycleDetection = 0;
static FAutoConsoleVariableRef CVarDumpExecutionGraphsOnCycleDetection(
	TEXT("EntityFrameWork.Execution.DumpGraphsOnCycleDetection"),
	GDumpExecutionGraphsOnCycleDetection,
	TEXT("Force a dump of the execution graph when a cycle is detected during it's update."),
	ECVF_Default);

static int32 GValidateExecutionGraphsOnRegistration = 0;
static FAutoConsoleVariableRef CVarValidateExecutionGraphsOnRegistration(
	TEXT("EntityFrameWork.Execution.ValidateOnRegistration"),
	GValidateExecutionGraphsOnRegistration,
	TEXT("Force a validation of the execution graph when nodes are added/removed."),
	ECVF_Default);


// Disable sharing of nodes until we move to an indirect system that allows this to happen without the returned FUpdateConnector needing to be changed
const bool GIsAllowObjectNodeSharing = false;

//----------------------------------------------------------------------//
// FExecutionSubGraph
//----------------------------------------------------------------------//

struct FExecutionSubGraph
{
	TArray<FUpdateNodeBase*>			UpdateNodeList; /*Sorted in dependencies*/
	TArray<FUpdateNodeBase*>			Nodes;
	//@todo-ec: use a different index/count for signalable nodes? would keep this array size down, but causes more space to be used in nodes....
	TBitArray<>							SignaledNode;
	bool								bNeedReorder = false;
	bool								bIsSignaled = false;
	bool								bIsSignalable = false;
	uint32								NumberOfNodes = 0;
	FUpdateNodeBase*					SuspendedNode = nullptr;
};

DEFINE_LOG_CATEGORY(LogExecutionManager);

//----------------------------------------------------------------------//
// FUpdateNodeBase
//----------------------------------------------------------------------//

FUpdateNodeBase::~FUpdateNodeBase()
{
}

void FUpdateNodeBase::ModifiedDependencies(FExecutionManager* Owner)
{
}

template<typename T>
void FUpdateNodeBase::ForAllOutgoing(T&& Function)
{
	// Signalable nodes are intentionally not iterated separately - they are already in RunBefore.
	for (FUpdateNodeBase* Node : Dependencies.RunBefore)
	{
		Function(*Node);
	}
}


template<typename T>
void FUpdateNodeBase::ForAll(T&& Function)
{
	// Signalable nodes are intentionally not iterated separately - they are already in RunBefore.
	for (FUpdateNodeBase* Node : Dependencies.RunBefore)
	{
		Function(*Node);
	}

	for (FUpdateNodeBase* Node : Dependencies.RunAfter)
	{
		Function(*Node);
	}
}

//----------------------------------------------------------------------//
// FUpdateNodeInterval
//----------------------------------------------------------------------//

void FNodeUpdateInterval::Set(float InInterval)
{
	Interval = InInterval;
	UpdateIntervalRemainder = 0.0f;
}

float FNodeUpdateInterval::UpdateInterval(float DeltaSeconds)
{
	if (Interval > 0)
	{
		SkippedUpdateTime += DeltaSeconds;

		UpdateIntervalRemainder -= DeltaSeconds;
		if (UpdateIntervalRemainder <= 0)
		{
			UpdateIntervalRemainder += Interval;
			float UpdateDeltaSeconds = SkippedUpdateTime;
			SkippedUpdateTime = 0;
			return UpdateDeltaSeconds;
		}

		return -1;
	}
	else
	{
		return DeltaSeconds;
	}
}

//----------------------------------------------------------------------//
// FUpdateSyncNode
//----------------------------------------------------------------------//

void FUpdateSyncNode::Run(float DeltaSeconds)
{
	// Nothing to do
}

void FUpdateSyncNode::DisableUpdate(const FUpdateConnector& Connector)
{
}


//----------------------------------------------------------------------//
// FUpdateNode
//----------------------------------------------------------------------//

void FUpdateNode::Run(float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FUpdateNode::Run);

	float IntervalDeltaSeconds = Interval.UpdateInterval(DeltaSeconds);
	if (IntervalDeltaSeconds >= 0 && !UpdateDisabled)
	{
		if (!Function)
		{
			UE_LOGF(LogExecutionManager, Error, "FUpdateNode.Function with name (%ls) is null.", *GetName());
			return;
		}
		Function(IntervalDeltaSeconds);
	}
}

void FUpdateNode::DisableUpdate(const FUpdateConnector& Connector)
{
	UpdateDisabled = true;
}

//----------------------------------------------------------------------//
// FUObjectUpdateNode
//----------------------------------------------------------------------//

void FUObjectUpdateNode::Run(float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FUObjectUpdateNode::Run);

	for (FUpdateObjectInfo& ObjectInfo : Objects)
	{
		if (UObject* Object = ObjectInfo.Object.Get())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*Object->GetClass()->GetName());
			const float IntervalDeltaSeconds = ObjectInfo.Interval.UpdateInterval(DeltaSeconds);
			if (IntervalDeltaSeconds >= 0 && !ObjectInfo.UpdateDisabled )
			{
				(Object->*Function)(IntervalDeltaSeconds);
			}
		}
	}
}

void FUObjectUpdateNode::DisableUpdate(const FUpdateConnector& Connector)
{
	for(FUpdateObjectInfo& Info : Objects)
	{
		if (Info.Object.HasSameIndexAndSerialNumber(Connector.Object))
		{
			//@todo-ec: Consider storing index in connector
			Info.UpdateDisabled = true;
			break;
		}
	}
}

void FUObjectUpdateNode::UpdateHash()
{
	Hash = HashSeed;
	Hash = CityHash64WithSeed((char*)&Function, sizeof(Function), Hash);
	Hash = CityHash64WithSeed((char*)&MaxThreadWidth, sizeof(MaxThreadWidth), Hash);
	for (auto& Value : Dependencies.RunBefore)
	{
		Hash = CityHash64WithSeed((char*)&Value, sizeof(Value), Hash);
	}
	for (auto& Value : Dependencies.Signalables)
	{
		Hash = CityHash64WithSeed((char*)&Value, sizeof(Value), Hash);
	}
	for (auto& Value : Dependencies.RunAfter)
	{
		Hash = CityHash64WithSeed((char*)&Value, sizeof(Value), Hash);
	}
}

void FUObjectUpdateNode::ModifiedDependencies(FExecutionManager* Owner)
{
	Owner->ObjectUpdateNodeModified(*this);
}

//----------------------------------------------------------------------//
// FContinuationNode
//----------------------------------------------------------------------//

void FContinuationNode::Run(float DT)
{
	// @todo-ec: no implementation yet
}

void FContinuationNode::DisableUpdate(const FUpdateConnector& Connector)
{
}

//----------------------------------------------------------------------//
// FExecutionManager
//----------------------------------------------------------------------//

FExecutionManager::FExecutionManager()
{
	bNeedReorder = false;
	bIsExecuting = false;
	bAllowContinuationReorders = false;
}

// Defaulted here (rather than in the header) because FExecutionSubGraph is forward-declared
// in the header and TUniquePtr<FExecutionSubGraph>'s destructor needs the complete type.
FExecutionManager::~FExecutionManager() = default;


// Registration & UnReregistration
FUpdateConnector FExecutionManager::RegisterSyncNode(FName Name, bool bSignalable, const FUpdateDependencies& Dependencies)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::RegisterSyncNode);

	FUpdateSyncNode& SyncNode = SyncNodes.Allocate();
	check(SyncNode.AllocIndex != INDEX_NONE);
	SyncNode.Type = FUpdateNodeBase::Sync;
	SyncNode.Name = Name;
	SyncNode.Index = IndexPool.AcquireIndex();
	SyncNode.bSignalable = bSignalable;
	//SyncNode.Interval.Set(Interval);
	bNeedReorder = true;

#if UE_EXECUTION_NODES_NAMES
	SyncNode.NodeName = Name.ToString();
#endif

	if (bIsExecuting)
	{
		// defer resolve until later
		SyncNode.bPendingFinishRegister = true;
		PendingOperations.Add([this, InDependencies = Dependencies, &SyncNode]()  mutable
			{
				ResolveDependencies(InDependencies, SyncNode.Dependencies, SyncNode);
				SyncNode.bPendingFinishRegister = false;
			});
	}
	else
	{
		ResolveDependencies(Dependencies, SyncNode.Dependencies, SyncNode);
	}

	ConditionalValidate();

	return FUpdateConnector(SyncNode);
}

FUpdateConnector FExecutionManager::RegisterFunction(TExecuteFn Function, const FUpdateDependencies& Dependencies, float Interval /*= 0.0f*/)
{
	return RegisterFunction(FName(), Function, Dependencies, Interval);
}

FUpdateConnector FExecutionManager::RegisterFunction(FName Name, TExecuteFn Function, const FUpdateDependencies& Dependencies, float Interval /*= 0.0f*/)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::RegisterFunction);

	// Make sure the function is valid, avoid discovery of an unbound TFunction later on
	check(Function);

	FUpdateNode& UpdateNode = UpdateNodes.Allocate();
	check(UpdateNode.AllocIndex != INDEX_NONE);
	UpdateNode.Type = FUpdateNodeBase::Function;
	UpdateNode.Interval.Set(Interval);
	UpdateNode.Function = Function;
	UpdateNode.Index = IndexPool.AcquireIndex();
	bNeedReorder = true;

#if UE_EXECUTION_NODES_NAMES
	UpdateNode.NodeName = Name.ToString();
#endif

	if (bIsExecuting)
	{
		// defer resolve until later
		UpdateNode.bPendingFinishRegister = true;
		PendingOperations.Add([this, InDependencies = Dependencies, &UpdateNode]()  mutable
		{
			ResolveDependencies(InDependencies, UpdateNode.Dependencies, UpdateNode);
			UpdateNode.bPendingFinishRegister = false; 
		});
	}
	else
	{
		ResolveDependencies(Dependencies, UpdateNode.Dependencies, UpdateNode);
	}

	ConditionalValidate();

	return FUpdateConnector(UpdateNode);
}

FUpdateConnector FExecutionManager::RegisterObjectFunction(UObject* Object, TUObjectExecuteFn Function, const FUpdateDependencies& Dependencies, float Interval /*= 0.0f*/, uint8 MaxThreadWidth /*= 1*/)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::RegisterObjectFunction);

	// This is simply not possible at the moment since the FUpdateConnector returned should be the right one
	// with dynamic discovery of similar instances sharing the same function/dependencies we just can't
	check (!bIsExecuting || !GIsAllowObjectNodeSharing);

	FUObjectUpdateNode& ObjectUpdateNode = UObjectUpdateNodes.Allocate();
	check(ObjectUpdateNode.AllocIndex != INDEX_NONE);
	ObjectUpdateNode.Type = FUpdateNodeBase::Object;
	ObjectUpdateNode.MaxThreadWidth = MaxThreadWidth;
	ObjectUpdateNode.Function = Function;

	// In this mode we'll never not use this node no need to defer acquiring the index
	if (!GIsAllowObjectNodeSharing)
	{
		ObjectUpdateNode.Index = IndexPool.AcquireIndex();
		ObjectUpdateNode.HashSeed = (int64)((uintptr_t)&ObjectUpdateNode);
	}

	auto FinishRegistration = [this, InDependencies = Dependencies, &ObjectUpdateNode, Function]() -> FUObjectUpdateNode*
	{
		ResolveDependencies(InDependencies, ObjectUpdateNode.Dependencies, ObjectUpdateNode, false);
		ObjectUpdateNode.UpdateHash();

		if (GIsAllowObjectNodeSharing)
		{
			if (FUObjectUpdateNode** ExistingNode = ObjectUpdateNodes.Find(ObjectUpdateNode.Hash))
			{
				checkf((*ExistingNode)->Function == Function, TEXT("Detected a hash collision!"));
				// update existing node to add object
				// so we release this node
				check(ObjectUpdateNode.Index == INDEX_NONE);
				UObjectUpdateNodes.Release(ObjectUpdateNode);
				return *ExistingNode;
			}
		}
		else
		{
			// keep new node
			if (ObjectUpdateNode.Index == INDEX_NONE)
			{
				ObjectUpdateNode.Index = IndexPool.AcquireIndex();
			}

			verify(ObjectUpdateNodes.Add(ObjectUpdateNode.Hash, &ObjectUpdateNode) == &ObjectUpdateNode);
			ResolveDependencies(InDependencies, ObjectUpdateNode.Dependencies, ObjectUpdateNode, true);
			bNeedReorder = true;
			return &ObjectUpdateNode;
		}		
	};

	FUObjectUpdateNode* Node = nullptr;

	
	if (bIsExecuting)
	{
		check(!bAllowContinuationReorders);


		// defer resolve until later
		ObjectUpdateNode.bPendingFinishRegister = true;
		PendingOperations.Add([FinishRegistration, &ObjectUpdateNode]()  mutable
		{
			ObjectUpdateNode.bPendingFinishRegister = false;
			FinishRegistration();
		});

		Node = &ObjectUpdateNode;
	}
	else
	{
		Node = FinishRegistration();
	}	
	check(Node);

	FUpdateObjectInfo ObjInfo;
	ObjInfo.Object = Object;
	ObjInfo.Interval.Set(Interval);
	Node->Objects.Add(ObjInfo);

	ConditionalValidate();

	return FUpdateConnector(*Node, Object);
}

FUpdateConnector FExecutionManager::RegisterContinuation(FName Name, const FUpdateDependencies& Dependencies)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::RegisterContinuation);

	FContinuationNode& ContinuationNode = ContinuationNodes.Allocate();
	check(ContinuationNode.AllocIndex != INDEX_NONE);
	ContinuationNode.Type = FUpdateNodeBase::Continuation;
	ContinuationNode.Name = Name;
	ContinuationNode.Index = IndexPool.AcquireIndex();
	bNeedReorder = true;

#if UE_EXECUTION_NODES_NAMES
	//ContinuationNode.NodeName = ??
#endif

	if (bIsExecuting)
	{
		ContinuationNode.bPendingFinishRegister = true;
		// defer resolve until later
		PendingOperations.Add([this, InDependencies = Dependencies, &ContinuationNode]()  mutable
			{
				ResolveDependencies(InDependencies, ContinuationNode.Dependencies, ContinuationNode);
				ContinuationNode.bPendingFinishRegister = false;
			});
	}
	else
	{
		ResolveDependencies(Dependencies, ContinuationNode.Dependencies, ContinuationNode);
	}

	ConditionalValidate();

	return FUpdateConnector(ContinuationNode);
}


void FExecutionManager::ResolveDependencies(const FUpdateDependencies& Dependencies, FResolvedUpdateDependencies& Resolved, FUpdateNodeBase& ForNode, bool bAllowExternalChanges)
{
	checkf(ForNode.IsValid(), TEXT("Expecting a valid connector"));

	TArray<FUpdateNodeBase*>	ModifiedNodes;
	for (const FUpdateConnector& Connector : Dependencies.Signalables)
	{
		checkf(Connector.UpdateNode, TEXT("Expecting a registered connector"));
		checkf(Connector.UpdateNode->IsValid(), TEXT("Expecting a valid connector"));

		//@todo-ec : check if we have an object and make sure the node is dissociated from it it's node into a new node?
		//linking the nodes without dissociating will work but might introduce unnecessary ordering constraints in a threaded environment
		Resolved.Signalables.Add(Connector.UpdateNode);
		Resolved.RunBefore.Add(Connector.UpdateNode);

		if (bAllowExternalChanges)
		{
			bool bWasAlreadyInSet;
			Connector.UpdateNode->Dependencies.RunAfter.Add(&ForNode, &bWasAlreadyInSet);

			if (!bWasAlreadyInSet)
			{
				check(Connector.UpdateNode->IsValid());
				ModifiedNodes.Add(Connector.UpdateNode);
			}
		}
	}

	for (const FUpdateConnector& Connector : Dependencies.RunBefore)
	{
		checkf(Connector.UpdateNode, TEXT("Expecting a registered connector"));
		checkf(Connector.UpdateNode->IsValid(), TEXT("Expecting a valid connector"));

		if (bAllowExternalChanges)
		{
			//@todo-ec : check if we have an object and make sure the node is dissociated from it it's node into a new node?
			bool bWasAlreadyInSet;
			Connector.UpdateNode->Dependencies.RunAfter.Add(&ForNode, &bWasAlreadyInSet);

			if (!bWasAlreadyInSet)
			{
				check(Connector.UpdateNode->IsValid());
				ModifiedNodes.Add(Connector.UpdateNode);
			}
		}

		//linking the nodes without dissociating will work but might introduce unnecessary ordering constraints in a threaded environment
		Resolved.RunBefore.Add(Connector.UpdateNode);
	}

	for (const FUpdateConnector& Connector : Dependencies.RunAfter)
	{
		checkf(Connector.UpdateNode, TEXT("Expecting a registered connector"));
		checkf(Connector.UpdateNode->IsValid(), TEXT("Expecting a valid connector"));

		if (bAllowExternalChanges)
		{
			//linking the nodes without dissociating will work but might introduce unnecessary ordering constraints in a threaded environment
			bool bWasAlreadyInSet;
			Connector.UpdateNode->Dependencies.RunBefore.Add(&ForNode, &bWasAlreadyInSet);

			if (!bWasAlreadyInSet)
			{
				check(Connector.UpdateNode->IsValid());
				ModifiedNodes.Add(Connector.UpdateNode);
			}
		}

		Resolved.RunAfter.Add(Connector.UpdateNode);
	}

	for (FUpdateNodeBase* Node : ModifiedNodes)
	{
		Node->ModifiedDependencies(this);
	}
	
	if (bAllowExternalChanges)
	{
		ConditionalValidate();
	}
}


void FExecutionManager::Unregister(FUpdateConnector& Connector)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::Unregister);

	UE_LOGF(LogExecutionManager, Verbose, "The connector %p (%p, %p) is being unregistered", &Connector, Connector.Object.Get(), Connector.UpdateNode);
	FUpdateNodeBase* UpdateNode = Connector.UpdateNode;

	//@todo-ec : Decide if we allow unregistration on unconnected connectors
	if (!Connector.IsConnected())
	{
		return;
	}

	//@todo-ec: make this a state var instead?
	auto HasSuspendedGraph = [this] () -> bool
	{
		for (const TUniquePtr<FExecutionSubGraph>& SubGraph : SubGraphs)
		{
			if (SubGraph->SuspendedNode)
			{
				return true;
			}
		}

		return false;
	};

	// If executing or in between continuation calls we must defer unregistration since we don't rebuild the 
	// graph on continue and doing the unregistration will leave a zombie node in the list to be called  (or
	// we rebuild the graph at the next continue but that seems abusive)
	if (bIsExecuting || UpdateNode->bPendingFinishRegister || (/*Connector.UpdateNode->SubGraph && */HasSuspendedGraph() && !bAllowContinuationReorders))
	{
		// prevent updates from being called (from the node) so
		UpdateNode->DisableUpdate(Connector);
		PendingOperations.Add([this, InConnector= FUpdateConnectorWeak(Connector)]()  mutable
		{
			Unregister(InConnector);
		});

		Connector.Reset();
		return;
	}

	if (Connector.UpdateNode->bSignalable || Connector.UpdateNode->bIsSignalable)
	{
		if (!Connector.UpdateNode->SubGraph)
		{
			// Could be in the signaled connnector list so we need to check and remove it from there
			SignaledConnectors.Remove(Connector);
		}
		else
		{
			Connector.UpdateNode->SubGraph->SignaledNode[Connector.UpdateNode->SubGraphIndex] = false;

			// note that the subgraph will keep being signaled since to be able to clear this flag we'd need
			// to refcount it
		}
	}

	if (UpdateNode->Type == FUpdateNodeBase::Object)
	{
		// remove object from list
		FUObjectUpdateNode& Node = *(FUObjectUpdateNode*)UpdateNode;

		Node.Objects.SetNum(Algo::RemoveIf(Node.Objects, [&Connector](FUpdateObjectInfo& Info)
			{
				return Info.Object.HasSameIndexAndSerialNumber(Connector.Object);
			}));

		if (Node.Objects.Num() > 0)
		{
			Connector.Reset();
			return;
		}
	}

	IndexPool.ReleaseIndex(UpdateNode->Index);

	if (UpdateNode->SubGraph)
	{
		UpdateNode->SubGraph->bNeedReorder = true;
	}

	// unregister from connected nodes
	for (FUpdateNodeBase* Node : UpdateNode->Dependencies.RunAfter)
	{
		Node->Dependencies.RunBefore.Remove(UpdateNode);
		Node->Dependencies.Signalables.Remove(UpdateNode);
	}

	for (FUpdateNodeBase* Node : UpdateNode->Dependencies.RunBefore)
	{
		Node->Dependencies.RunAfter.Remove(UpdateNode);
	}

	switch(UpdateNode->Type)
	{
		case FUpdateNodeBase::Sync:
			SyncNodes.Release(*(FUpdateSyncNode*)UpdateNode);
			break;
		case FUpdateNodeBase::Function:
			UpdateNodes.Release(*(FUpdateNode*)UpdateNode);
			break;
		case FUpdateNodeBase::Object:
			ObjectUpdateNodes.Remove(((FUObjectUpdateNode*)UpdateNode)->Hash);
			UObjectUpdateNodes.Release(*(FUObjectUpdateNode*)UpdateNode);
			break;
		case FUpdateNodeBase::Continuation:
			ContinuationNodes.Release(*(FContinuationNode*)UpdateNode);
			break;
		default:
			check(false);
	}

	Connector.Reset();
	ConditionalValidate();

	bNeedReorder = true;
}

void FExecutionManager::RunAfter(FUpdateConnector& Node, FUpdateConnector& RunAfter)
{
	if (bIsExecuting)
	{
		PendingOperations.Add([this, InNode= FUpdateConnectorWeak(Node), InRunAfter= FUpdateConnectorWeak(RunAfter)]() mutable
		{
			this->RunAfter(InNode, InRunAfter);
		});

		return;
	}


	//@todo-ec : Modification of dependencies on object callback nodes requires rehashing/registration
	// both node and runafter may end up being modified if this happens

	check(Node.UpdateNode->IsValid());
	check(RunAfter.UpdateNode->IsValid());
	check(!GIsAllowObjectNodeSharing || !Node.Object.IsValid());
	check(!GIsAllowObjectNodeSharing || !RunAfter.Object.IsValid());

	Node.UpdateNode->Dependencies.RunAfter.Add(RunAfter.UpdateNode);
	RunAfter.UpdateNode->Dependencies.RunBefore.Add(Node.UpdateNode);

	if (Node.UpdateNode->SubGraph)
		Node.UpdateNode->SubGraph->bNeedReorder = true;
	if (RunAfter.UpdateNode->SubGraph)
		RunAfter.UpdateNode->SubGraph->bNeedReorder = true;

	ConditionalValidate();

	bNeedReorder = true;
}

void FExecutionManager::RunBefore(FUpdateConnector& Node, FUpdateConnector& RunBefore)
{
	RunAfter(RunBefore, Node);
}

void FExecutionManager::Signal(FUpdateConnector& Connector)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::Signal);

	checkf(Connector.UpdateNode, TEXT("Expecting a registered connector"));

	// Newly added nodes go into the pending signal connector list
	if (!Connector.UpdateNode->SubGraph)
	{
		checkf(Connector.UpdateNode->bSignalable, TEXT("Expecting an explicitely signalable connector"));
		SignaledConnectors.Add(Connector);
		return;
	}

	Signal(Connector.UpdateNode);
}

void FExecutionManager::Signal(TNotNull<FUpdateNodeBase*> UpdateNode)
{
	checkf(UpdateNode->bIsSignalable, TEXT("Expecting a signalable connector"));

	if (UpdateNode->SubGraph->bIsSignalable)
	{
		if (!UpdateNode->SubGraph->bIsSignaled)
		{
			check(SignaledGraphs.Find(UpdateNode->SubGraph) == INDEX_NONE);
			SignaledGraphs.Add(UpdateNode->SubGraph);
			UpdateNode->SubGraph->bIsSignaled = true;
		}
	}

	// Immediately signal all bIsSignalable subnodes so they can be queried later
	if(!UpdateNode->SubGraph->SignaledNode[UpdateNode->SubGraphIndex])
	{
		UpdateNode->SubGraph->SignaledNode[UpdateNode->SubGraphIndex] = true;

		for(FUpdateNodeBase* SignalableNode : UpdateNode->Dependencies.RunBefore)
		{
			if (SignalableNode->bIsSignalable && SignalableNode->SubGraph && 
				!SignalableNode->SubGraph->SignaledNode[SignalableNode->SubGraphIndex])
			{
				Signal(SignalableNode);
			}
		}
	}
}

bool FExecutionManager::IsSignaled(FUpdateConnector& Connector) const
{	
	TSet<FUpdateNodeBase*> VisitedNodes;
	return IsSignaled(Connector, VisitedNodes);
}

bool FExecutionManager::IsSignaled(FUpdateConnector& Connector, TSet<FUpdateNodeBase*>& VisitedNodes) const
{
	FUpdateNodeBase* UpdateNode = Connector.UpdateNode;	
	
	if (UpdateNode)
	{
		if (UpdateNode->SubGraph && UpdateNode->SubGraph->bIsSignalable && UpdateNode->SubGraph->bIsSignaled)
		{
			return true;
		}
		else if (!UpdateNode->SubGraph)		
		{
			if (SignaledConnectors.Contains(Connector))
			{
				return true;
			}

			// avoid infinite recursion if the graph is not built correctly			
			VisitedNodes.Add(UpdateNode);

			// check nodes we're running after to see if they're signaled
			for (FUpdateNodeBase* RunAfter : UpdateNode->Dependencies.RunAfter)
			{
				FUpdateConnectorWeak WeakConnector(*RunAfter);
				
				if (!VisitedNodes.Contains(RunAfter) && IsSignaled(WeakConnector, VisitedNodes))
				{
					return true;
				}

				
			}
		}
	}

	return false;
}


void FExecutionManager::ObjectUpdateNodeModified(FUObjectUpdateNode& Node)
{
	const uint32 OldHash = Node.Hash;

	Node.UpdateHash();

	if (OldHash != Node.Hash)
	{
		bNeedReorder = true;

		ObjectUpdateNodes.Remove(OldHash);

		//@todo-ec make this case work but it can only be handled upstream
		check(!ObjectUpdateNodes.Find(Node.Hash));

		ObjectUpdateNodes.Add(Node.Hash, &Node);
	}

}

template<typename T>
void FExecutionManager::ForAllNodes(T&& Functor)
{
	for(FUObjectUpdateNode& Node : UObjectUpdateNodes)
	{
		if (Node.IsValid())
			Functor(Node);
	}

	for (FUpdateNode& Node : UpdateNodes)
	{
		if (Node.IsValid())
			Functor(Node);
	}

	for (FUpdateSyncNode& Node : SyncNodes)
	{
		if (Node.IsValid())
			Functor(Node);
	}

	for (FContinuationNode& Node : ContinuationNodes)
	{
		if (Node.IsValid())
			Functor(Node);
	}
}


void FExecutionManager::LogNode(FUpdateNodeBase* Node, bool bLogDependencies /* = false*/, const TCHAR* Desc /*= nullptr*/, ELogVerbosity::Type Verbosity /*= ELogVerbosity::Log*/)
{
	static const TCHAR* TypeToName[] = {
		TEXT("Sync"),
		TEXT("Function"),
		TEXT("Object"),
		TEXT("Continuation"),
		TEXT("Invalid") };

	FString Dependencies;

	if (bLogDependencies)
	{
		for (FUpdateNodeBase* NodeDep : Node->Dependencies.RunAfter)
		{
			Dependencies.Appendf(TEXT("\n\tRunAfter %s Node: %s (%p)"), TypeToName[NodeDep->Type], *NodeDep->GetName(), NodeDep);
		}

		for (FUpdateNodeBase* NodeDep : Node->Dependencies.RunBefore)
		{
			Dependencies.Appendf(TEXT("\n\tRunBefore %s Node: %s (%p)"), TypeToName[NodeDep->Type], *NodeDep->GetName(), NodeDep);
		}

		for (FUpdateNodeBase* NodeDep : Node->Dependencies.Signalables)
		{
			Dependencies.Appendf(TEXT("\n\tSignalable %s Node: %s (%p)"), TypeToName[NodeDep->Type], *NodeDep->GetName(), NodeDep);
		}
	}

	const TCHAR* DescStr = Desc ? Desc : TEXT("");

	switch (Verbosity)
	{
		case ELogVerbosity::Fatal:
			UE_LOGF(LogExecutionManager, Fatal, "%ls %ls Node %ls (%p)%ls", DescStr, TypeToName[Node->Type], *Node->GetName(), Node, *Dependencies);
			break;
		case ELogVerbosity::Error:
			UE_LOGF(LogExecutionManager, Error, "%ls %ls Node %ls (%p)%ls", DescStr, TypeToName[Node->Type], *Node->GetName(), Node, *Dependencies);
			break;
		case ELogVerbosity::Warning:
			UE_LOGF(LogExecutionManager, Warning, "%ls %ls Node %ls (%p)%ls", DescStr, TypeToName[Node->Type], *Node->GetName(), Node, *Dependencies);
			break;
		default:
			UE_LOGF(LogExecutionManager, Log, "%ls %ls Node %ls (%p)%ls", DescStr, TypeToName[Node->Type], *Node->GetName(), Node, *Dependencies);
			break;
	}
}

void FExecutionManager::ConditionalValidate()
{
	if (GValidateExecutionGraphsOnRegistration)
	{
		ValidateGraph();
	}
}

void FExecutionManager::ValidateGraph()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::ValidateGraph);

	TArray<uint32>	LocalNodeToSubGraphId;
	LocalNodeToSubGraphId.SetNumZeroed(IndexPool.GetMaxIndex()+1);
	uint32 SubGraphId = 0;

	// Flood fill the graph
	ForAllNodes([this, &SubGraphId, &LocalNodeToSubGraphId](FUpdateNodeBase& Node)
	{		
		auto FillFrom = [this, &SubGraphId, &LocalNodeToSubGraphId](const auto& FillFromFn, FUpdateNodeBase& FromNode) -> void
			{
				LocalNodeToSubGraphId[FromNode.Index] = SubGraphId;
				
				FromNode.ForAll([this, &SubGraphId, &LocalNodeToSubGraphId, &FromNode, FillFromFn](FUpdateNodeBase& Node)
					{
						if (LocalNodeToSubGraphId[Node.Index] == 0)
						{
							FillFromFn(FillFromFn, Node);
						}
						else if (LocalNodeToSubGraphId[Node.Index] != SubGraphId)
						{
							UE_LOGF(LogExecutionManager, Error, "Invalid dependency links detected for the following nodes");
							// if 2 graphs intersects this way we have an invalid link construction
							LogNode(&FromNode, true, TEXT("From Node:"), ELogVerbosity::Error);
							LogNode(&Node, true, TEXT("To Node:"), ELogVerbosity::Error);
							check(LocalNodeToSubGraphId[Node.Index] == SubGraphId);
						}
					});
			};

		if (LocalNodeToSubGraphId[Node.Index] == 0)
		{
			SubGraphId++;
			FillFrom(FillFrom, Node);
		}
	});
}

void FExecutionManager::AssignSubGraphs()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::AssignSubGraphs);

	//@todo-ec : Assign graph while nodes are added if the dependencies allow it to reduce the number of rebuilds we need to do

	// to backup all signaled nodes
	TArray<FUpdateNodeBase*>	SignaledNodes;

	// Clear all ptrs in node
	ForAllNodes([&SignaledNodes](FUpdateNodeBase& Node)
	{
		if (Node.SubGraph != nullptr)
		{
			if (Node.SubGraph->SignaledNode[Node.SubGraphIndex])
				SignaledNodes.Add(&Node);
		}
		Node.SubGraph = nullptr;
	});

	//@todo-ec : Graph recyling here plz
	// SubGraphs owns the heap allocations via TUniquePtr, so Reset() destroys them.
	// SignaledGraphs and NonSignalableGraphs are non-owning aliases; clearing them
	// before SubGraphs avoids leaving dangling raw pointers.
	SignaledGraphs.Reset();
	NonSignalableGraphs.Reset();
	SubGraphs.Reset();

	// Flood fill the graph
	ForAllNodes([this](FUpdateNodeBase& Node)
	{
		uint32 SubGraphIndex = 0;
		FExecutionSubGraph* Graph = nullptr;

		auto FillFrom =[&SubGraphIndex, &Graph, this](const auto& FillFromFn, FUpdateNodeBase& FromNode) -> void
		{
			FromNode.SubGraph = Graph;
			FromNode.SubGraphIndex = SubGraphIndex++;
			Graph->Nodes.Add(&FromNode);

			FromNode.ForAll([&SubGraphIndex, Graph, FillFromFn, this, &FromNode](FUpdateNodeBase& Node)
			{
				if (Node.SubGraph == nullptr)
				{
					FillFromFn(FillFromFn, Node);
				}
				else
				{
					// if 2 graphs intersects this way we have an invalid link construction
					if (Node.SubGraph != Graph)
					{
						UE_LOGF(LogExecutionManager, Warning, "FExecutionManager::AssignSubGraphs : Node %ls is improperly linked can't assign subgraphs.", *Node.GetName());

						LogNode(&FromNode, true, TEXT("From Node:"), ELogVerbosity::Warning);
						LogNode(&Node, true, TEXT("To Node:"), ELogVerbosity::Warning);
						
						ValidateGraph();
					}

					check(Node.SubGraph == Graph);
				}
			});
		};

		if (Node.SubGraph == nullptr)
		{
			TUniquePtr<FExecutionSubGraph> NewGraph = MakeUnique<FExecutionSubGraph>();
			// Graph aliases the heap-allocated FExecutionSubGraph that's about to be owned by SubGraphs.
			// TArray growth relocates the TUniquePtr handles, not the underlying FExecutionSubGraph,
			// so this raw pointer (and FromNode.SubGraph assignments below it) remain valid.
			Graph = NewGraph.Get();
			SubGraphs.Add(MoveTemp(NewGraph));
			FillFrom(FillFrom, Node);

			Graph->SignaledNode.Init(false, SubGraphIndex);
			Graph->bNeedReorder = true;
			Graph->NumberOfNodes = SubGraphIndex;
		}
	});

	for (FUpdateNodeBase* Node : SignaledNodes)
	{
		Node->SubGraph->SignaledNode[Node->SubGraphIndex] = true;
		Node->SubGraph->bIsSignaled = true; // will be cleared by topological sort if graph is no longer signalable
	}

}

void FExecutionManager::ReOrderNodesAndBreakCycles()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::ReOrderNodesAndBreakCycles);

	//@todo-ec investigate if we can isolate sections of the graph as "connection peninsulas" and do partial updates (phases with no outgoing connections would be a good 1st test) and concurrent update	if (bNeedReorder)
	if (bNeedReorder)
	{
		bool bDumpGraphs = false;

		// @todo-ec : Since we're doing SCC detection now, it's probably possible to skip this traversal
		AssignSubGraphs();

		// Build execution list for each Graph
		for (const TUniquePtr<FExecutionSubGraph>& OwnedGraph : SubGraphs)
		{
			FExecutionSubGraph* Graph = OwnedGraph.Get();
			TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::ReOrderNodesAndBreakCycles::SubGraph);
			//@todo-ec : Various optimizations still possible here to avoid allocations of temp buffers everytime we need it
			// need to consider tradeoffs before deciding, it's also possible to do index compaction on the nodes

			// skip unmodified graphs
			if (!Graph->bNeedReorder)
			{
				continue;
			}

			Graph->UpdateNodeList.Empty();
			uint32 GraphNumberOfNodes = Graph->NumberOfNodes;

			TArray<FUpdateNodeBase*>	Nodes;
			Nodes.Init(nullptr, GraphNumberOfNodes);

			// Build adjacency list
			TArray<uint32>					NodeEdgesIndex;
			NodeEdgesIndex.Init(~0, GraphNumberOfNodes + 1);

			TArray<uint32>					Edges;	//@todo-ec : maintain a count of the number of edges so we can do 1 reserve, keep the memory allocated in-between calls? need to compare alloc cost VS algo cost before deciding

			auto InsertDependencies = [&NodeEdgesIndex, &Edges, &Nodes](FUpdateNodeBase& Node)
			{
				NodeEdgesIndex[Node.SubGraphIndex] = Edges.Num();
				Nodes[Node.SubGraphIndex] = &Node;

				//@todo-ec : Use ForAllOutgoing if we don't need to differentiate between signalable or not
				// Signalable nodes are already in RunBefore - no separate iteration needed.
				for (FUpdateNodeBase* ToNode : Node.Dependencies.RunBefore)
				{
					Edges.Add(ToNode->SubGraphIndex);
				}
			};


			TArray<FUpdateNodeBase*> HeadNodes;

			for (FUpdateNodeBase* Node : Graph->Nodes)
			{
				InsertDependencies(*Node);
				if (Node->Dependencies.RunAfter.Num() == 0)
					HeadNodes.Add(Node);
			}

			// sentinel value to avoid boundary condition
			NodeEdgesIndex[GraphNumberOfNodes] = Edges.Num();


			// Try to find strongly connected components algorithm (Tarjan's algorithmm )
			TArray<uint32>		Discovery;
			TArray<uint32>		Lowest;
			TArray<uint32>		NodeStack;
			TBitArray			OnStack;

			Discovery.Init(UINT32_MAX, GraphNumberOfNodes);
			Lowest.Init(UINT32_MAX, GraphNumberOfNodes);
			OnStack.Init(false, GraphNumberOfNodes);
			NodeStack.Reserve(GraphNumberOfNodes);

			uint32	VisitOrder = 0;

			auto ForAllEdges = [&NodeEdgesIndex, &Edges](uint32 NodeIndex, const auto& Callback)
			{
				uint32 NbEdges = NodeEdgesIndex[NodeIndex + 1] - NodeEdgesIndex[NodeIndex];
				uint32 BaseEdgeIndex = NodeEdgesIndex[NodeIndex];

				// Go through edges backwards to maintain execution order similar to registration order
				for (int32 i = NbEdges-1; i >= 0 ; i--)
				{
					uint32 ToEdge = Edges[i + BaseEdgeIndex];
					Callback(ToEdge);
				}
			};

			TArray<uint32>	SCCs;
			TArray<uint32>	ReverseTSort;

			auto TarjanDFS = [&ForAllEdges, &Discovery, &Lowest, &OnStack, &NodeStack, &VisitOrder, &ReverseTSort, &SCCs](const auto& DFSFn, uint32 NodeIndex) -> void
			{
				Discovery[NodeIndex] = VisitOrder;
				Lowest[NodeIndex] = VisitOrder;
				VisitOrder++;

				OnStack[NodeIndex] = true;
				NodeStack.Push(NodeIndex);

				ForAllEdges(NodeIndex, [&DFSFn, &Discovery, &Lowest, &OnStack, NodeIndex](uint32 ToNodeIndex)
				{
					if (Discovery[ToNodeIndex] == UINT32_MAX)
					{
						DFSFn(DFSFn, ToNodeIndex);

						Lowest[NodeIndex] = FMath::Min(Lowest[NodeIndex], Lowest[ToNodeIndex]);
					}
					else if (OnStack[ToNodeIndex])
					{
						Lowest[NodeIndex]= FMath::Min(Lowest[NodeIndex], Discovery[ToNodeIndex]);
					}
				});

				if (Lowest[NodeIndex] == Discovery[NodeIndex])
				{
					ReverseTSort.Add(UINT32_MAX);
					uint32 Index = 0;

					if (NodeStack.Top() != NodeIndex)
					{
						SCCs.Add(ReverseTSort.Num());
					}

					while (NodeStack.Top() != NodeIndex)
					{
						Index = NodeStack.Pop();
						OnStack[Index] = false;
						ReverseTSort.Add(Index);
					}

					Index = NodeStack.Pop();
					check (Index == NodeIndex);
					OnStack[Index] = false;
					ReverseTSort.Add(Index);
				}
			};

			// start from head nodes....
			if (HeadNodes.Num())
			{
				for (FUpdateNodeBase* Node : HeadNodes)
				{
					uint32 NodeIndex = Node->SubGraphIndex;

					if (Discovery[NodeIndex] == UINT32_MAX)
					{
						TarjanDFS(TarjanDFS, NodeIndex);
					}
				}
			}
			else
			{
				// typically this is how it's done, but since we know the headnodes we start there to have a
				// more intuitive update order (updates will be made in registration order)
				//
				// if we're using this version there's no headnode, so most likely there are SCCs/cycles
				for (uint32 NodeIndex = 0; NodeIndex < GraphNumberOfNodes; NodeIndex++)
				{
					if (Discovery[NodeIndex] == UINT32_MAX)
					{
						TarjanDFS(TarjanDFS, NodeIndex);
					}
				}
			}

			for (uint32 SCCNodeIndex : SCCs)
			{
				bDumpGraphs = true;

				UE_LOGF(LogExecutionManager, Error, "Cycle detected in Updates");

				//@todo-ec : Identify which mechanism we desire for this reporting which node in the graph causes the cycle
				// Callstack of registration? Human readable name for the invoke target? User supplied name?
				// Have to consisder we'll heavily interact with verse so the actual mechanism should play nice
				// with this
				//
				// Having an actual user suplied name per node would be greatly benificial for profiling/debugging
				uint32 CycleNodeIndex = SCCNodeIndex;

				while ((uint32)ReverseTSort.Num() > CycleNodeIndex && ReverseTSort[CycleNodeIndex] != UINT32_MAX)
				{
					// Identify the node causing the cycle
					FUpdateNodeBase* Node = Nodes[ReverseTSort[CycleNodeIndex]];

					UE_LOGF(LogExecutionManager, Log, "Node %ls (%p) is in a cycle", *Node->GetName(), Node);
					CycleNodeIndex++;
				}

			}

			// Reverse iterate through list to produce the topological sort
			for (int Index = ReverseTSort.Num()-1; Index >= 0; Index--)
			{
				if (ReverseTSort[Index] != UINT32_MAX)
				{
					Graph->UpdateNodeList.Add(Nodes[ReverseTSort[Index]]);
				}
			}

			// evaluate whether the graphs is a signalable one
			// a signalable graph is a graph starting only from signalable sync nodes
			// this means all nodes without an previous node 0 must be sync signalable nodes
			bool bSignalable = true;
			for (FUpdateNodeBase* Node : HeadNodes)
			{
				if (!Node->bSignalable)
				{
					bSignalable = false;
					break;
				}
			}

			Graph->bIsSignalable = bSignalable;
			if (!bSignalable)
			{
				NonSignalableGraphs.Add(Graph);
				Graph->bIsSignaled = false;
			}
			else if (Graph->bIsSignaled)
			{
				SignaledGraphs.Add(Graph);
			}


			// Mark all nodes in signalable chains as signalables
			for (FUpdateNodeBase* Node : Graph->UpdateNodeList)
			{
				Node->bIsSignalable = Node->bSignalable;
				if (!Node->bIsSignalable)
				{
					bool bDependantNodeAreSignalables = false;

					for (FUpdateNodeBase* PrevNode : Node->Dependencies.RunAfter)
					{
						if (!PrevNode->bIsSignalable && !PrevNode->Dependencies.Signalables.Contains(Node))
						{
							break;
						}
						else
						{
							bDependantNodeAreSignalables = true;
						}
					}

					Node->bIsSignalable = bDependantNodeAreSignalables;
				}
			}

			Graph->bNeedReorder = false;

		}

		if ((bDumpGraphs && GDumpExecutionGraphsOnCycleDetection)  || GDumpExecutionGraphs)
		{
			DumpGraphs();
		}

	}

	bNeedReorder = false;
}

void FExecutionManager::ReOrderNodes()
{
	//@todo-ec investigate if we can isolate sections of the graph as "connection peninsulas" and do partial updates (phases with no outgoing connections would be a good 1st test) and concurrent updates
	if (bNeedReorder)
	{
		AssignSubGraphs();

		// Build execution list for each Graph
		for (const TUniquePtr<FExecutionSubGraph>& OwnedGraph : SubGraphs)
		{
			FExecutionSubGraph* Graph = OwnedGraph.Get();
			// skip unmodified graphs
			if (!Graph->bNeedReorder)
			{
				continue;
			}

			Graph->UpdateNodeList.Empty();
			uint32 GraphNumberOfNodes = Graph->NumberOfNodes;

			//@todo-ec actual topological sort goes here
			TArray<FUpdateNodeBase*>	Nodes;
			Nodes.Init(nullptr, GraphNumberOfNodes);

			// Build adjacency list
			TArray<uint32>					NodeEdgesIndex;
			NodeEdgesIndex.Init(~0, GraphNumberOfNodes +1);

			TArray<uint32>					Edges;	//@todo-ec : maintain a count of the number of edges so we can do 1 reserve, keep the memory allocated in-between calls? need to compare alloc cost VS algo cost before deciding

			auto InsertDependencies = [&NodeEdgesIndex, &Edges, &Nodes](FUpdateNodeBase& Node)
			{
				NodeEdgesIndex[Node.SubGraphIndex] = Edges.Num();
				Nodes[Node.SubGraphIndex] = &Node;

				//@todo-ec : Use ForAllOutgoing if we don't need to differentiate between signalable or not
				// Signalable nodes are already in RunBefore - no separate iteration needed.
				for (FUpdateNodeBase* ToNode :  Node.Dependencies.RunBefore)
				{
					Edges.Add(ToNode->SubGraphIndex);
				}
			};

			for (FUpdateNodeBase* Node : Graph->Nodes)
			{
				InsertDependencies(*Node);
			}

			// sentinel value to avoid boundary condition
			NodeEdgesIndex[GraphNumberOfNodes] = Edges.Num();

			// Topological sort (Kahn's algorithm)

			// Establish Indegree count
			TArray<uint32>	IndegreeCount;	//ie the number of links going in a node
			IndegreeCount.Init(0, GraphNumberOfNodes);

			for (uint32 FromEdgeIndex = 0; FromEdgeIndex < GraphNumberOfNodes; FromEdgeIndex++)
			{
				uint32 NbEdges = NodeEdgesIndex[FromEdgeIndex + 1] - NodeEdgesIndex[FromEdgeIndex];

				uint32 BaseEdgeIndex = NodeEdgesIndex[FromEdgeIndex];

				for (uint32 i = 0; i < NbEdges; i++)
				{
					uint32 ToEdge = Edges[i+BaseEdgeIndex];
					IndegreeCount[ToEdge]++;
				}
			}

			uint32 VisitedCount = 0;

			TArray<uint32> Queue;

			// Prime with indegree 0
			for(int32 i = 0; i < IndegreeCount.Num(); i++)
			{
				if (IndegreeCount[i] == 0)
					Queue.Add(i);
			}

			// evaluate whether the graphs is a signalable one
			// a signalable graph is a graph starting only from signalable sync nodes
			// this means all nodes with an indegree of 0 must be sync signalable nodes
			bool bSignalable = true;
			for (int32 i : Queue)
			{
				if (!Nodes[i]->bSignalable)
				{
					bSignalable = false;
					break;
				}
			}

			Graph->bIsSignalable = bSignalable;

			if (Queue.Num() == 0 && GraphNumberOfNodes)
			{
				//Cycle detected


			}

			while (Queue.Num() != 0)
			{
				uint32 NodeIndex = Queue[0];
				Queue.RemoveAt(0);

				Graph->UpdateNodeList.Add(Nodes[NodeIndex]);

				// decrement indegree for nodes we reference
				uint32 NbEdges = NodeEdgesIndex[NodeIndex + 1] - NodeEdgesIndex[NodeIndex];
				uint32 BaseEdgeIndex = NodeEdgesIndex[NodeIndex];

				for (uint32 i = 0; i < NbEdges; i++)
				{
					uint32 EdgeIndex = Edges[i + BaseEdgeIndex];
					IndegreeCount[EdgeIndex]--;
					if (IndegreeCount[EdgeIndex] == 0)
					{
						Queue.Add(EdgeIndex);
					}
				}

				VisitedCount++;
			}

			if (VisitedCount != GraphNumberOfNodes)
			{
				// Cycle detected
				check(false);
			}

			// Mark all nodes in signalable chains as signalables
			for(FUpdateNodeBase* Node :  Graph->UpdateNodeList)
			{
				Node->bIsSignalable = Node->bSignalable;
				if (!Node->bIsSignalable)
				{
					bool bDependantNodeAreSignalables = false;

					for (FUpdateNodeBase* PrevNode :  Node->Dependencies.RunAfter)
					{
						if (!PrevNode->bIsSignalable && !PrevNode->Dependencies.Signalables.Contains(Node))
						{
							break;
						}
						else
						{
							bDependantNodeAreSignalables = true;
						}
					}

					Node->bIsSignalable = bDependantNodeAreSignalables;
				}
			}

			Graph->bNeedReorder = false;

		}
	}

	bNeedReorder = false;
}

void FExecutionManager::ExecutePendingOperations()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::Execute::ExecutePending);

	while (!PendingOperations.IsEmpty())
	{
		TArray<TFunction<void()>> CurrentlyPending = MoveTemp(PendingOperations);

		for (TFunction<void()>& Op : CurrentlyPending)
		{
			Op();
		}
	}
}

bool FExecutionManager::RunGraph(FExecutionSubGraph& Graph, FUpdateNodeBase* FromNode, float DT)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::Execute::RunGraph);

	checkf(!FromNode || FromNode->Type == FUpdateNodeBase::Continuation, TEXT("Expected to continue from a continuation node"));
	checkf(Graph.SuspendedNode == FromNode, TEXT("There is a mismatch in the continuation logic"));
	TGuardValue<bool>	Executing(bIsExecuting, true);

	for (FUpdateNodeBase* Node : Graph.UpdateNodeList)
	{
		// Restart execution at specified node if any
		if(FromNode)
		{
			if(FromNode != Node)
			{
				continue;
			}
			FromNode = nullptr;
			Graph.SuspendedNode = nullptr;
		}
		else if (Node->Type == FUpdateNodeBase::Continuation)
		{
			Graph.SuspendedNode = Node;
			return false;
		}

		if (!Node->bIsSignalable || Graph.SignaledNode[Node->SubGraphIndex])
		{
			Node->Run(DT);

			if (Node->bIsSignalable)
			{
				// auto signal nodes staged to run after that were not initially signalable
				for (FUpdateNodeBase* DependantNode : Node->Dependencies.RunBefore)
				{
					//@todo-ec: There are many strategies to avoid a search here (bitmask for signalables, bitpacking the flag in the ptr, 2 arrays, 1 array sorted [signalable/non-signalable] with an index indicating where it's split)
					// we'll choose the best one further down the line when the data structure is closer to final state
					if (!Node->Dependencies.Signalables.Contains(DependantNode))
					{
						Graph.SignaledNode[DependantNode->SubGraphIndex] = true;
					}
				}
			}
		}
	}

	//@todo-ec: Execute pending after each graph? Or once after all graphs
	//ExecutePendingOperations();

	// Reset all signals since we're done with this graph
	Graph.SignaledNode.SetRange(0, Graph.SignaledNode.Num(), false);

	return true;
}

bool FExecutionManager::Execute(float DT)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(ExecutionManager);
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::Execute);

	if (PendingOperations.Num())
	{
		TGuardValue<bool> Guard(bAllowContinuationReorders, true);
		ExecutePendingOperations();
	}
	ReOrderNodesAndBreakCycles();

	// @todo-ec : add support for interval management
	// @todo-ec : add support for multithreaded execution

	bool bAllGraphHaveFinishExecuting = true;

	// 1. Start by executing any non signalable graphs
	for (FExecutionSubGraph* Graph : NonSignalableGraphs)
	{
		checkf(Graph, TEXT("Expecting a valid graph"));
		checkf(!Graph->bIsSignalable, TEXT("Not expecting a signalable graph in the non signalable list"));

		// If graph was suspended, discard it as users did not resume it but the frame was restarted
		Graph->SuspendedNode = nullptr;

		bAllGraphHaveFinishExecuting &= RunGraph(*Graph, nullptr, DT);
	}

	// 2. Trigger all pending signals
	if (!SignaledConnectors.IsEmpty())
	{
		TArray<FUpdateConnectorWeak> ConnectorsToSignal(MoveTemp(SignaledConnectors));
		for (FUpdateConnector& Connector : ConnectorsToSignal)
		{
			Signal(Connector);
		}
	}

	// 3. Now execute any signaled graphs
	for(TArray<FExecutionSubGraph*>::TIterator Itr(SignaledGraphs); Itr; ++Itr)
	{
		FExecutionSubGraph* Graph = *Itr;
		checkf(Graph, TEXT("Expecting a valid graph"));
		checkf(Graph->bIsSignalable, TEXT("Not expecting a non signalable graph in the signaled list"));
		checkf(!Graph->SuspendedNode, TEXT("Not expecting any suspended graph at this stage of the execution"));

		if (RunGraph(*Graph, /*FromNode*/nullptr, DT))
		{
			Graph->bIsSignaled = false;
			Graph->SuspendedNode = nullptr;
			Itr.RemoveCurrent();
		}
		else
		{
			bAllGraphHaveFinishExecuting = false;
		}
	}

	if (bAllGraphHaveFinishExecuting)
	{
		checkf(SignaledGraphs.IsEmpty(), TEXT("Expecting all signaled graphs to be executed"));
		// @todo-ec: Once per run for now, still pondering the implications
		ExecutePendingOperations();
	}

	return bAllGraphHaveFinishExecuting;
}

bool FExecutionManager::CanBeContinued(FUpdateConnectorRef FromConnector)
{
	FUpdateNodeBase* FromNode = ((FUpdateConnector&)FromConnector).UpdateNode;
	checkf(FromNode, TEXT("Expecting a update node to continue on"));
	checkf(FromNode->Type == FUpdateNodeBase::Continuation, TEXT("Expecting a continuation update node to continue on"));

	const FExecutionSubGraph* FromGraph = FromNode->SubGraph;

	if (FromGraph && !FromGraph->bIsSignalable)
	{
		return (!FromGraph->SuspendedNode || FromGraph->SuspendedNode == FromNode);
	}

	return false;
}

bool FExecutionManager::ContinuationIsEmpty(FUpdateConnectorRef FromConnector)
{
	FUpdateNodeBase* FromNode = ((FUpdateConnector&)FromConnector).UpdateNode;
	checkf(FromNode, TEXT("Expecting a update node to continue on"));

	const FExecutionSubGraph* FromGraph = FromNode->SubGraph;
	if (!FromGraph)
	{
		// Nothing to continue, not bounded to any subgraph yet
		return true;
	}

	if (!FromGraph->bIsSignalable)
	{
		bool bConnectorNodeFound = false;

		// find the continuation node in the execution list for FromGraph
		for (FUpdateNodeBase* Node : FromGraph->UpdateNodeList)
		{
			if (!bConnectorNodeFound && Node == FromNode)
			{
				bConnectorNodeFound = true;
			}
			else if (bConnectorNodeFound)
			{
				switch(Node->Type)
				{
					case FUpdateNodeBase::Continuation:
					{
						return true;
					}
					case FUpdateNodeBase::Sync:
					{
						// ok to skip those we can continue
						break;
					}
					default:
					{
						return false;
					}
				}
			}
		}

		// reached end of graph, ok to skip continuation
		return true;
	}

	return false;
}


bool FExecutionManager::Continue(FUpdateConnectorRef FromConnector, float DT)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(ExecutionManager);
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::Continue);

	FUpdateNodeBase* FromNode = ((FUpdateConnector&)FromConnector).UpdateNode;
	checkf(FromNode, TEXT("Expecting a update node to continue on"));

	const FExecutionSubGraph* FromGraph = FromNode->SubGraph;
	if (!FromGraph)
	{
		// Nothing to continue, not bounded to any subgraph yet
		return false;
	}

	bool bAllGraphHaveFinishExecuting = true;

	// 1. check if this graph is a non signalable one
	if (!FromGraph->bIsSignalable)
	{
		for (FExecutionSubGraph* Graph : NonSignalableGraphs)
		{
			if (FromGraph != Graph)
			{
				continue;
			}

			if (!Graph->SuspendedNode && Graph->UpdateNodeList[0] == FromNode)
			{
				Graph->SuspendedNode = FromNode;
			}

			checkf(!Graph->bIsSignalable, TEXT("Not expecting a signalable graph in the non signalable list"));
			bAllGraphHaveFinishExecuting &= RunGraph(*Graph, FromNode, DT);

			FromGraph = nullptr;
			FromNode = nullptr;

			// All non signalable graph should have been ran in the execute, just need to continue the specified one
			break;
		}
	}

	// 2. Trigger all pending signals
	if (!SignaledConnectors.IsEmpty())
	{
		TArray<FUpdateConnectorWeak> ConnectorsToSignal(MoveTemp(SignaledConnectors));
		for (FUpdateConnector& Connector : ConnectorsToSignal)
		{
			Signal(Connector);
		}
	}

	// 3. Continue on the signaled graphs
	for (TArray<FExecutionSubGraph*>::TIterator Itr(SignaledGraphs); Itr; ++Itr)
	{
		FExecutionSubGraph* Graph = *Itr;
		checkf(Graph, TEXT("Expecting a valid graph"));
		checkf(Graph->bIsSignalable, TEXT("Not expecting a non signalable graph in the signaled list"));

		// Do not continue any suspended graph if it is not the one we were told to continue
		if (Graph->SuspendedNode && Graph != FromGraph)
		{
			bAllGraphHaveFinishExecuting = false;
			continue;
		}

		checkf(FromGraph == nullptr || FromGraph == Graph, TEXT("The first graph we should resume should be the one passed in parameter, otherwise all the other one should be suspended"));

		if (RunGraph(*Graph, FromNode, DT))
		{
			Graph->bIsSignaled = false;
			Itr.RemoveCurrent();
		}
		else
		{
			bAllGraphHaveFinishExecuting = false;
		}
		FromGraph = nullptr;
		FromNode = nullptr;
	}

	if (bAllGraphHaveFinishExecuting)
	{
		checkf(SignaledGraphs.IsEmpty(), TEXT("Expecting all signaled graphs to be executed"));
		// @todo-ec: Once per run for now, still pondering the implications
		// @todo-ec: Track pending operations per subgraph so we can do it as we're executing
		//ExecutePendingOperations();
	}

	checkf(!FromGraph, TEXT("Expecting to have found the node to continue by this time"));

	return bAllGraphHaveFinishExecuting;
}

void FExecutionManager::DumpGraphs()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::DumpGraphs);

	FArchive* GraphFile = IFileManager::Get().CreateFileWriter(TEXT("ExecutionGraph.dot"));

	GraphFile->Logf(TEXT("digraph ExecutionManager"));
	GraphFile->Logf(TEXT("{"));
	GraphFile->Logf(TEXT("    compound = true;"));
	GraphFile->Logf(TEXT("    newrank = true;"));

	for (const TUniquePtr<FExecutionSubGraph>& Graph : SubGraphs)
	{
		// start subgraph
		GraphFile->Logf(TEXT("    subgraph"));
		GraphFile->Logf(TEXT("    {"));

		// dump nodes
		for (FUpdateNodeBase* Node : Graph->UpdateNodeList)
		{
			const TCHAR* Shape = TEXT("box");
			FString		Name = Node->GetName();

			//@todo-ec : Change API to force providing a name? Or figure a way to extract an interesting one from the provided data.
			// Use ptr when there's no name...
			if (Name.IsEmpty())
			{
				Name = FString::Printf(TEXT("Node_%p"), Node);
			}

			switch(Node->Type)
			{
				case FUpdateNodeBase::Sync:
					if (Node->bSignalable)
						Shape = TEXT("diamond");
					else
						Shape = TEXT("ellipse");
					break;
				case FUpdateNodeBase::Function:
					Shape = TEXT("parallelogram");
					break;
				case FUpdateNodeBase::Object:
				{
					Shape = TEXT("box");
					FUObjectUpdateNode* ObjNode = (FUObjectUpdateNode*)Node;
					if (ObjNode->Objects.Num() && ObjNode->Objects[0].Object.IsValid())
					{
						Name += " " + ObjNode->Objects[0].Object->GetName();
					}
					break;
				}
				case FUpdateNodeBase::Continuation:
				{
					FContinuationNode* ContinuationNode = (FContinuationNode*)Node;
					Shape = TEXT("octagon");
					Name += " " + ContinuationNode->Name.ToString();
					break;
				}
			}

			GraphFile->Logf(TEXT("        node%p [label=\"%s\", shape=%s]"), Node, *Name, Shape);
		}

		GraphFile->Logf(TEXT("    }"));
	}

	for (const TUniquePtr<FExecutionSubGraph>& Graph : SubGraphs)
	{
		// dump links
		for (FUpdateNodeBase* Node : Graph->UpdateNodeList)
		{
			for (FUpdateNodeBase* DependantNode : Node->Dependencies.RunBefore)
			{
				GraphFile->Logf(TEXT("    node%p -> node%p"), Node, DependantNode);
			}
		}
	}

	GraphFile->Logf(TEXT("}"));

	GraphFile->Close();
	delete GraphFile;

}

