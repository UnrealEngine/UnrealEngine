// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExecutionManager.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Misc/HashBuilder.h"
#include "Containers/BitArray.h"
#include "Templates/NonNullPointer.h"
#include "Algo/RemoveIf.h"
#include "HAL/FileManager.h"

#if UE_ENABLE_EXECUTIONMANAGER_CAPTURE 
#include "ExecutionManagerCapture.h"
#endif

#if UE_ENABLE_EXECUTIONMANAGER_CAPTURE
#define UE_EXEC_CAPTURE(Expr) \
		if (CaptureRecorder) { CaptureRecorder->Expr; }
	
#define UE_EXEC_CAPTURE_SCOPED(OnEnter, OnExit) \
		if (CaptureRecorder) { CaptureRecorder->OnEnter; } \
		ON_SCOPE_EXIT { if (CaptureRecorder) { CaptureRecorder->OnExit; } };
#else
#define UE_EXEC_CAPTURE(Expr)
#define UE_EXEC_CAPTURE_SCOPED(OnEnter, OnExit)
#endif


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

static int32 GIncrementalNodeInserts = 1;
static FAutoConsoleVariableRef CVarGIncrementalNodeInserts(
	TEXT("EntityFrameWork.Execution.IncrementalNodeInserts"),
	GIncrementalNodeInserts,
	TEXT("Attempt to insert registered execution nodes incrementally in the graph, avoid rebuilding the graph for all Register/Unregister calls"),
	ECVF_Default);

static int32 GIncrementalNodeRemovals = 1;
static FAutoConsoleVariableRef CVarIncrementalNodeRemovals(
	TEXT("EntityFrameWork.Execution.IncrementalNodeRemovals"),
	GIncrementalNodeRemovals,
	TEXT("Compact subgraphs incrementally on node removal instead of triggering a full rebuild each time"),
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
	// UpdateNodeList not yet materialised; nodes accumulating before connecting to the main graph
	bool								bStaging = false;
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
	bIncrementalInsert = !!GIncrementalNodeInserts;
	bIncrementalRemove = !!GIncrementalNodeRemovals;

	// Create the default root node to group all loose nodes in a graph and avoid management costs
	Root = RegisterSyncNode(FName("Root"), false, FUpdateDependencies{});
}

// Defaulted here (rather than in the header) because FExecutionSubGraph is forward-declared
// in the header and TUniquePtr<FExecutionSubGraph>'s destructor needs the complete type.
FExecutionManager::~FExecutionManager()
{
#if UE_ENABLE_EXECUTIONMANAGER_CAPTURE
	if (CaptureRecorder)
	{
		CaptureRecorder->DetachFromManager();
		CaptureRecorder = nullptr;
	}
#endif
	Unregister(Root);
}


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
				TryIncrementalInsert(SyncNode);
			});
	}
	else
	{
		ResolveDependencies(Dependencies, SyncNode.Dependencies, SyncNode);
		TryIncrementalInsert(SyncNode);
	}

	ConditionalValidate();

	FUpdateConnector Result(SyncNode);
	UE_EXEC_CAPTURE(OnRegisterSyncNode(Name, bSignalable, Dependencies, Result));
	return Result;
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
			TryIncrementalInsert(UpdateNode);
		});
	}
	else
	{
		ResolveDependencies(Dependencies, UpdateNode.Dependencies, UpdateNode);
		TryIncrementalInsert(UpdateNode);
	}

	ConditionalValidate();

	FUpdateConnector Result(UpdateNode);
	UE_EXEC_CAPTURE(OnRegisterFunction(Name, Dependencies, Interval, Result));
	return Result;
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
			TryIncrementalInsert(ObjectUpdateNode);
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

	FUpdateConnector Result(*Node, Object);
	UE_EXEC_CAPTURE(OnRegisterObjectFunction(FName(), Dependencies, Interval, MaxThreadWidth, Result));
	return Result;
}

FUpdateConnector FExecutionManager::RegisterContinuation(FName Name, const FUpdateDependencies& Dependencies)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::RegisterContinuation);

	FContinuationNode& ContinuationNode = ContinuationNodes.Allocate();
	check(ContinuationNode.AllocIndex != INDEX_NONE);
	ContinuationNode.Type = FUpdateNodeBase::Continuation;
	ContinuationNode.Name = Name;
	ContinuationNode.Index = IndexPool.AcquireIndex();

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
				TryIncrementalInsert(ContinuationNode);
			});
	}
	else
	{
		ResolveDependencies(Dependencies, ContinuationNode.Dependencies, ContinuationNode);
		TryIncrementalInsert(ContinuationNode);
	}

	ConditionalValidate();

	FUpdateConnector Result(ContinuationNode);
	UE_EXEC_CAPTURE(OnRegisterContinuation(Name, Dependencies, Result));
	return Result;
}


void FExecutionManager::ResolveDependencies(const FUpdateDependencies& Dependencies, FResolvedUpdateDependencies& Resolved, FUpdateNodeBase& ForNode, bool bAllowExternalChanges)
{
	checkf(ForNode.IsValid(), TEXT("Expecting a valid connector"));

	TArray<FUpdateNodeBase*>	ModifiedNodes;

	auto ClearRootNodeConnection = [this, &ModifiedNodes](const FUpdateConnector& ForNode)
	{
		// detect/clear default connections to root node
		if (IsConnectedToDefaultRootNode(ForNode))
		{
			// Only dirty when the node is already in a non-staging subgraph (i.e. it survived a
			// prior Execute and was incrementally inserted). Removing the Root auto-edge severs
			// it from the rest of that clean subgraph, so dirty it to force repartitioning.
			// Also dirty all staging subgraphs: they may carry RunAfter edges into the dirtied
			// non-staging subgraph; leaving them clean would create a cross-graph edge from a
			// clean node into a nil-SubGraph node, violating AssignSubGraphs's self-containment
			// assumption.
			//
			// Skip the dirty when the node is in a staging subgraph: Strategy C/D will place
			// this node and its new caller together during the same registration pass. Dirtying
			// a staging subgraph here would cause Strategy E to fire and leave the caller with
			// SubGraph==nullptr, while Strategy D later materialises the staging subgraph and
			// clears bNeedReorder -- producing a clean subgraph with an unplaced neighbour.
			if (ForNode.UpdateNode->SubGraph && !ForNode.UpdateNode->SubGraph->bStaging)
			{
				MarkSubGraphDirty(*ForNode.UpdateNode->SubGraph);
				for (TUniquePtr<FExecutionSubGraph>& OwnedGraph : SubGraphs)
				{
					if (OwnedGraph->bStaging)
					{
						MarkSubGraphDirty(*OwnedGraph);
					}
				}
			}

			// clear dependency to root node
			ForNode.UpdateNode->Dependencies.RunAfter.Empty();

			Root.UpdateNode->Dependencies.RunBefore.Remove(ForNode.UpdateNode);

			ModifiedNodes.Add(Root.UpdateNode);
		}
	};

	// Adding nodes without dependencies automatically connects them to the root node to avoid creating a ton of single node groups (will be undone if other nodes are connected to the node)
	if (Dependencies.IsEmpty() && Root.IsConnected())
	{		
		Resolved.RunAfter.Add(Root.UpdateNode);
		if (bAllowExternalChanges)
		{
			Root.UpdateNode->Dependencies.RunBefore.Add(&ForNode);
			ModifiedNodes.Add(Root.UpdateNode);
		}		
	}
	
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
			ClearRootNodeConnection(Connector);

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
			ClearRootNodeConnection(Connector);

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
			ClearRootNodeConnection(Connector);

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


bool FExecutionManager::IsConnectedToDefaultRootNode(const FUpdateConnector& Connector) const
{
	return Connector.UpdateNode->Dependencies.RunBefore.IsEmpty() &&
		Connector.UpdateNode->Dependencies.Signalables.IsEmpty() &&
		Connector.UpdateNode->Dependencies.RunAfter.Num() == 1 &&
		Connector.UpdateNode->Dependencies.RunAfter.Contains(Root.UpdateNode);
}

void FExecutionManager::PropagateSignalability(FExecutionSubGraph& Graph, int32 StartIndex, TBitArray<>* InitialChangedNodes)
{
	const int32 NodeCount = Graph.UpdateNodeList.Num();

	// When propagating from a specific insertion point (StartIndex > 0), existing nodes'
	// bSignalable and predecessor lists are stable -- the newly inserted node and any successor
	// whose bIsSignalable actually changes need re-evaluation. Track which nodes changed so
	// the forward pass can skip branches unreachable from the insertion point.
	// For full re-propagation (StartIndex == 0) stored values may be stale (removal, merge,
	// or reorder), so every node must be visited unconditionally.
	const bool bUseDirtyTracking = StartIndex > 0;
	TBitArray<> ChangedNodes;
	if (bUseDirtyTracking)
	{
		if (InitialChangedNodes && InitialChangedNodes->Num() == NodeCount)
		{
			ChangedNodes = MoveTemp(*InitialChangedNodes);
		}
		else
		{
			ChangedNodes.Init(false, NodeCount);
		}
		// Always seed the start node: for insertion it is the new node whose successors'
		// predecessor sets grew; for removal it is the earliest direct successor whose
		// predecessor set shrank. In both cases the value-change guard below is insufficient
		// because the predecessor set itself changed, not just a predecessor's value.
		ChangedNodes[StartIndex] = true;
	}

	for (int32 i = StartIndex; i < NodeCount; ++i)
	{
		FUpdateNodeBase* GraphNode = Graph.UpdateNodeList[i];

		if (bUseDirtyTracking && i > StartIndex)
		{
			// A node must be processed if it was explicitly seeded (e.g. a direct successor of a
			// removed node whose predecessor set shrank) OR if one of its current predecessors
			// changed value. Checking only predecessors misses the seeded case: the removed
			// predecessor is already absent from RunAfter so no predecessor bit is set.
			bool bShouldProcess = ChangedNodes[i];
			if (!bShouldProcess)
			{
				// PrevNode->TopologicalIndex is safe to use as a ChangedNodes index here because
				// dirty tracking (bUseDirtyTracking) is only active when StartIndex > 0, which
				// only happens via Strategy B (single non-staging subgraph window-splice). Strategy B
				// is only reached when all of the new node's deps are in this same subgraph, and the
				// AssignSubGraphs invariant guarantees that existing nodes in a clean non-staging
				// subgraph only carry RunAfter edges to nodes within the same subgraph. Additionally,
				// Unregister() removes a node from all neighbours' RunAfter/RunBefore sets immediately
				// (not lazily), so bPendingRemove nodes are never present in RunAfter at this point.
				// Together these ensure every PrevNode here has a valid TopologicalIndex in [0, NodeCount).
				for (FUpdateNodeBase* PrevNode : GraphNode->Dependencies.RunAfter)
				{
					if (ChangedNodes[PrevNode->TopologicalIndex])
					{
						bShouldProcess = true;
						break;
					}
				}
			}
			if (!bShouldProcess)
			{
				continue;
			}
		}

		const bool bOldIsSignalable = GraphNode->bIsSignalable;
		GraphNode->bIsSignalable = GraphNode->bSignalable;
		if (!GraphNode->bIsSignalable)
		{
			bool bPredecessorChainSignalable = false;
			for (FUpdateNodeBase* PrevNode : GraphNode->Dependencies.RunAfter)
			{
				if (!PrevNode->bIsSignalable && !PrevNode->Dependencies.Signalables.Contains(GraphNode))
				{
					break;
				}
				else
				{
					bPredecessorChainSignalable = true;
				}
			}
			GraphNode->bIsSignalable = bPredecessorChainSignalable;
		}

		if (bUseDirtyTracking && GraphNode->bIsSignalable != bOldIsSignalable)
		{
			ChangedNodes[i] = true;
		}
	}
}

// When HeadNodes is provided, uses it directly (e.g. ReOrderNodesAndBreakCycles already has
// it pre-built). Otherwise scans UpdateNodeList for head nodes (no RunAfter).
void FExecutionManager::UpdateGraphSignalability(FExecutionSubGraph& Graph, const TArray<FUpdateNodeBase*>* HeadNodes)
{
	bool bSignalable = true;
	if (HeadNodes)
	{
		for (FUpdateNodeBase* Node : *HeadNodes)
		{
			if (!Node->bSignalable)
			{
				bSignalable = false;
				break;
			}
		}
	}
	else
	{
		for (FUpdateNodeBase* Node : Graph.UpdateNodeList)
		{
			if (Node->Dependencies.RunAfter.IsEmpty() && !Node->bSignalable)
			{
				bSignalable = false;
				break;
			}
		}
	}
	Graph.bIsSignalable = bSignalable;
	if (bSignalable)
	{
		NonSignalableGraphs.Remove(&Graph);
		if (Graph.bIsSignaled)
		{
			SignaledGraphs.AddUnique(&Graph);
		}
	}
	else
	{
		SignaledGraphs.Remove(&Graph);
		NonSignalableGraphs.AddUnique(&Graph);
		Graph.bIsSignaled = false;
	}
}

void FExecutionManager::MaterializeStagingSubGraph(FExecutionSubGraph& Graph)
{
	check(Graph.bStaging);
	const int32 StagingNodeCount = Graph.Nodes.Num();
	Graph.UpdateNodeList.Reserve(StagingNodeCount);

	TArray<int32, TInlineAllocator<16>> InDegree;
	InDegree.SetNumZeroed(StagingNodeCount);
	for (FUpdateNodeBase* Node : Graph.Nodes)
	{
		for (FUpdateNodeBase* Succ : Node->Dependencies.RunBefore)
		{
			if (Succ->SubGraph == &Graph)
			{
				InDegree[Succ->SubGraphIndex]++;
			}
		}
	}

	TArray<FUpdateNodeBase*, TInlineAllocator<16>> Queue;
	for (FUpdateNodeBase* Node : Graph.Nodes)
	{
		if (InDegree[Node->SubGraphIndex] == 0)
		{
			Queue.Add(Node);
		}
	}

	while (Queue.Num() > 0)
	{
		FUpdateNodeBase* StagingNode = Queue.Pop(EAllowShrinking::No);
		StagingNode->TopologicalIndex = Graph.UpdateNodeList.Num();
		Graph.UpdateNodeList.Add(StagingNode);
		for (FUpdateNodeBase* Succ : StagingNode->Dependencies.RunBefore)
		{
			if (Succ->SubGraph == &Graph && --InDegree[Succ->SubGraphIndex] == 0)
			{
				Queue.Add(Succ);
			}
		}
	}

	// Cycle fallback: append any node Kahn's algorithm could not reach.
	// All such nodes are part of a cycle; the order here is arbitrary and must be fixed
	// by ReOrderNodesAndBreakCycles before the next Execute.
	bool bHasCycle = false;
	for (FUpdateNodeBase* Node : Graph.Nodes)
	{
		if (Node->TopologicalIndex == INDEX_NONE)
		{
			Node->TopologicalIndex = Graph.UpdateNodeList.Num();
			Graph.UpdateNodeList.Add(Node);
			bHasCycle = true;
		}
	}

	Graph.SignaledNode.Init(false, StagingNodeCount);
	Graph.bStaging = false;
	if (bHasCycle)
	{
		// Arbitrary order is not a valid topological sort. Mark dirty so ReOrderNodesAndBreakCycles
		// runs on the next Execute and TryIncrementalInsert's Strategy D guard rejects this graph.
		// MarkSubGraphDirty sets both Graph.bNeedReorder and the manager-level bNeedReorder.
		MarkSubGraphDirty(Graph);
	}
	else
	{
		Graph.bNeedReorder = false;
	}
	// Signal migration is deferred to after PropagateSignalability so bIsSignalable is
	// valid when Signal(Node) is called. See the D1 loop in TryIncrementalInsert.
}

void FExecutionManager::Unregister(FUpdateConnector& Connector)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::Unregister);

	UE_LOGF(LogExecutionManager, Verbose, "The connector %p (%p, %p) is being unregistered", &Connector, Connector.Object.Get(), Connector.UpdateNode);

	UE_EXEC_CAPTURE(OnUnregister(Connector));

	FUpdateNodeBase* UpdateNode = Connector.UpdateNode;

	//@todo-ec : Decide if we allow unregistration on unconnected connectors
	if (!Connector.IsConnected())
	{
		return;
	}

	checkf(!Connector.UpdateNode->bPendingRemove, TEXT("Attempting to unregister a node that is already pending removal"));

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
		// Always remove from SignaledConnectors -- a node signaled while staging and then materialized
		// into a real subgraph (e.g. via ReOrderNodesAndBreakCycles) may still have a live entry here.
		SignaledConnectors.Remove(Connector);
		if (Connector.UpdateNode->SubGraph && !Connector.UpdateNode->SubGraph->bStaging)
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

	// Strip back-references from neighbours immediately so dep edges are always consistent.
	for (FUpdateNodeBase* Node : UpdateNode->Dependencies.RunAfter)
	{
		Node->Dependencies.RunBefore.Remove(UpdateNode);
		Node->Dependencies.Signalables.Remove(UpdateNode);
	}
	for (FUpdateNodeBase* Node : UpdateNode->Dependencies.RunBefore)
	{
		Node->Dependencies.RunAfter.Remove(UpdateNode);
	}

	if (!bIncrementalRemove)
	{
		// Non-incremental: perform subgraph bookkeeping immediately at the call site, matching the
		// TryIncrementalInsert pattern where bIncrementalInsert=false triggers dirty-marking without
		// deferring to a batch pass. Pool release is still deferred via PendingRemovals to prevent
		// ABA pool-slot recycling before the next Execute.
		if (UpdateNode->SubGraph)
		{
			if (UpdateNode->SubGraph->bStaging)
			{
				const int32 RemovedIdx = UpdateNode->SubGraphIndex;
				UpdateNode->SubGraph->Nodes.RemoveSingleSwap(UpdateNode);
				UpdateNode->SubGraph->NumberOfNodes--;
				if (UpdateNode->SubGraph->Nodes.IsEmpty())
				{
					SubGraphs.RemoveAll([UpdateNode](const TUniquePtr<FExecutionSubGraph>& G) { return G.Get() == UpdateNode->SubGraph; });
				}
				else if (RemovedIdx < UpdateNode->SubGraph->Nodes.Num())
				{
					UpdateNode->SubGraph->Nodes[RemovedIdx]->SubGraphIndex = RemovedIdx;
				}
			}
			else
			{
				// Remove from Nodes so AssignSubGraphs does not dereference the pending-release node.
				UpdateNode->SubGraph->Nodes.RemoveSingleSwap(UpdateNode);
				UpdateNode->SubGraph->NumberOfNodes--;
				MarkSubGraphDirty(*UpdateNode->SubGraph);
			}
			UpdateNode->SubGraph = nullptr;
		}
	}

	// Defer pool release to FlushPendingRemovals. For the incremental path this also defers subgraph
	// compaction; for the non-incremental path the subgraph bookkeeping above is already complete.
	UpdateNode->bPendingRemove = true;
	PendingRemovals.Add(UpdateNode);

	Connector.Reset();
}

void FExecutionManager::RunAfter(FUpdateConnector& Node, FUpdateConnector& RunAfter)
{
	UE_EXEC_CAPTURE(OnRunAfter(Node, RunAfter));

	if (bIsExecuting)
	{
		PendingOperations.Add([this, InNode= FUpdateConnectorWeak(Node), InRunAfter= FUpdateConnectorWeak(RunAfter)]() mutable
		{
			this->RunAfter(InNode, InRunAfter);
		});

		return;
	}

	// detect/clear default connections to root node
	if (IsConnectedToDefaultRootNode(Node))
	{
		// clear dependency to root node
		Node.UpdateNode->Dependencies.RunAfter.Empty();
		Root.UpdateNode->Dependencies.RunBefore.Remove(Node.UpdateNode);

		if (Root.UpdateNode->SubGraph)
			MarkSubGraphDirty(*Root.UpdateNode->SubGraph);
	}

	if (IsConnectedToDefaultRootNode(RunAfter))
	{
		// clear dependency to root node
		RunAfter.UpdateNode->Dependencies.RunAfter.Empty();
		Root.UpdateNode->Dependencies.RunBefore.Remove(RunAfter.UpdateNode);

		if (Root.UpdateNode->SubGraph)
			MarkSubGraphDirty(*Root.UpdateNode->SubGraph);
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
	{
		MarkSubGraphDirty(*Node.UpdateNode->SubGraph);
	}
	if (RunAfter.UpdateNode->SubGraph)
	{
		MarkSubGraphDirty(*RunAfter.UpdateNode->SubGraph);
	}

	ConditionalValidate();
}

void FExecutionManager::RunBefore(FUpdateConnector& Node, FUpdateConnector& RunBefore)
{
	RunAfter(RunBefore, Node);
}

void FExecutionManager::Signal(FUpdateConnector& Connector)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::Signal);

	UE_EXEC_CAPTURE(OnSignal(Connector));

	checkf(Connector.UpdateNode, TEXT("Expecting a registered connector"));

	// Newly added nodes, or nodes in staging subgraphs (not yet materialised), go into the
	// pending signal list and are processed after materialisation at Execute() time.
	if (!Connector.UpdateNode->SubGraph || Connector.UpdateNode->SubGraph->bStaging)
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
		if (UpdateNode->SubGraph && !UpdateNode->SubGraph->bStaging && UpdateNode->SubGraph->bIsSignalable && UpdateNode->SubGraph->bIsSignaled)
		{
			return true;
		}
		else if (!UpdateNode->SubGraph || UpdateNode->SubGraph->bStaging)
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
		if (GIsAllowObjectNodeSharing)
		{
			bNeedReorder = true;
		}		
		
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

// Mark a subgraph dirty and ensure the manager-level bNeedReorder is also set.
// Always use this instead of setting Graph.bNeedReorder directly to keep the two flags in sync.
void FExecutionManager::MarkSubGraphDirty(FExecutionSubGraph& Graph) 
{ 
	Graph.bNeedReorder = true; 
	bNeedReorder = true; 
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

void FExecutionManager::ReleaseNodeResources(FUpdateNodeBase* Node)
{
	IndexPool.ReleaseIndex(Node->Index);

	switch(Node->Type)
	{
		case FUpdateNodeBase::Sync:
			SyncNodes.Release(*(FUpdateSyncNode*)Node);
			break;
		case FUpdateNodeBase::Function:
			UpdateNodes.Release(*(FUpdateNode*)Node);
			break;
		case FUpdateNodeBase::Object:
			ObjectUpdateNodes.Remove(((FUObjectUpdateNode*)Node)->Hash);
			UObjectUpdateNodes.Release(*(FUObjectUpdateNode*)Node);
			break;
		case FUpdateNodeBase::Continuation:
			ContinuationNodes.Release(*(FContinuationNode*)Node);
			break;
		default:
			check(false);
	}
}

void FExecutionManager::FlushPendingRemovals()
{	
	if (PendingRemovals.IsEmpty())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::FlushPendingRemovals);

	if (bIncrementalRemove)
	{
		FlushPendingRemovalsIncremental();
		return;
	}

	// Non-incremental path: subgraph bookkeeping was already done in Unregister; only release pool resources.
	for (FUpdateNodeBase* Node : PendingRemovals)
	{
		Node->bPendingRemove = false;
		ReleaseNodeResources(Node);
	}

	PendingRemovals.Reset();
	ConditionalValidate();
}

void FExecutionManager::FlushPendingRemovalsIncremental()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::FlushPendingRemovalsIncremental);

	// Group pending removals by subgraph so each subgraph is compacted in one pass.
	TMap<FExecutionSubGraph*, TArray<FUpdateNodeBase*>> BySubGraph;
	for (FUpdateNodeBase* Node : PendingRemovals)
	{
		if (Node->SubGraph)
		{
			BySubGraph.FindOrAdd(Node->SubGraph).Add(Node);
		}
	}

	for (auto& [Graph, RemovedNodes] : BySubGraph)
	{
		const int32 OldSize = Graph->Nodes.Num();

		// Bitset indexed by old SubGraphIndex -- avoids TSet hash overhead on the compaction and BFS paths.
		// Track index bounds so compaction passes only scan the range where removals can occur.
		TBitArray<> RemovedBits;
		RemovedBits.Init(false, OldSize);
		int32 MinRemovedSubIdx = OldSize;
		int32 MaxRemovedSubIdx = 0;
		int32 MinRemovedTopIdx = Graph->UpdateNodeList.Num();
		int32 MaxRemovedTopIdx = 0;
		for (FUpdateNodeBase* Node : RemovedNodes)
		{
			RemovedBits[Node->SubGraphIndex] = true;
			MinRemovedSubIdx = FMath::Min(MinRemovedSubIdx, static_cast<int32>(Node->SubGraphIndex));
			MaxRemovedSubIdx = FMath::Max(MaxRemovedSubIdx, static_cast<int32>(Node->SubGraphIndex));
			MinRemovedTopIdx = FMath::Min(MinRemovedTopIdx, Node->TopologicalIndex);
			MaxRemovedTopIdx = FMath::Max(MaxRemovedTopIdx, Node->TopologicalIndex);
		}

		// Collect survivor nodes directly adjacent to any removed node. Only these can become
		// isolated after removal -- non-adjacent survivors always retain a non-removed path.
		// Uses RemovedBits (old SubGraphIndex) and a second bitset to deduplicate in one pass.
		TArray<FUpdateNodeBase*, TInlineAllocator<16>> SurvivorNeighbors;
		{
			TBitArray<> SeenNeighbor;
			SeenNeighbor.Init(false, OldSize);
			for (FUpdateNodeBase* Node : RemovedNodes)
			{
				for (FUpdateNodeBase* Neighbor : Node->Dependencies.RunBefore)
				{
					if (Neighbor->SubGraph == Graph && !RemovedBits[Neighbor->SubGraphIndex] && !SeenNeighbor[Neighbor->SubGraphIndex])
					{
						SeenNeighbor[Neighbor->SubGraphIndex] = true;
						SurvivorNeighbors.Add(Neighbor);
					}
				}
				for (FUpdateNodeBase* Neighbor : Node->Dependencies.RunAfter)
				{
					if (Neighbor->SubGraph == Graph && !RemovedBits[Neighbor->SubGraphIndex] && !SeenNeighbor[Neighbor->SubGraphIndex])
					{
						SeenNeighbor[Neighbor->SubGraphIndex] = true;
						SurvivorNeighbors.Add(Neighbor);
					}
				}
			}
		}

		if (Graph->bStaging || Graph->bNeedReorder)
		{
			// Staging or already-dirty subgraph: remove nodes from the list and let the
			// non-incremental rebuild handle the rest.
			Graph->Nodes.RemoveAll([&RemovedBits](FUpdateNodeBase* Node) { return RemovedBits[Node->SubGraphIndex]; });
			Graph->NumberOfNodes = Graph->Nodes.Num();

			if (Graph->Nodes.IsEmpty())
			{
				SignaledGraphs.Remove(Graph);
				NonSignalableGraphs.Remove(Graph);
				SubGraphs.RemoveAll([Graph](const TUniquePtr<FExecutionSubGraph>& G) { return G.Get() == Graph; });
			}
			else if (Graph->bStaging)
			{
				for (int32 i = 0; i < Graph->Nodes.Num(); ++i)
				{
					Graph->Nodes[i]->SubGraphIndex = i;
				}
			}
			else
			{
				MarkSubGraphDirty(*Graph);
			}
			continue;
		}

		// Clean subgraph: batch compaction without a full Tarjan rebuild.

		// Compact SignaledNode before mutating the lists. Iterating old indices 0..OldSize-1 in order
		// and skipping removed produces new indices matching the post-compaction order of Graph->Nodes,
		// so no pointer bookkeeping is required.
		{
			const bool bHadSignaledState = Graph->SignaledNode.Num() > 0;
			TBitArray<> NewSignaled;
			for (int32 i = 0; i < OldSize; ++i)
			{
				if (!RemovedBits[i])
				{
					NewSignaled.Add(bHadSignaledState && Graph->SignaledNode[i]);
				}
			}
			Graph->SignaledNode = MoveTemp(NewSignaled);
		}

		// Compact UpdateNodeList: only [MinRemovedTopIdx, MaxRemovedTopIdx] needs checking;
		// the prefix is already in place and the tail is bulk-moved.
		{
			FUpdateNodeBase** ListData = Graph->UpdateNodeList.GetData();
			const int32 ListSize = Graph->UpdateNodeList.Num();
			int32 WritePos = MinRemovedTopIdx;
			for (int32 i = MinRemovedTopIdx; i <= MaxRemovedTopIdx; ++i)
			{
				if (!RemovedBits[ListData[i]->SubGraphIndex])
				{
					ListData[WritePos++] = ListData[i];
				}
			}
			const int32 TailCount = ListSize - (MaxRemovedTopIdx + 1);
			if (TailCount > 0)
			{
				FMemory::Memmove(ListData + WritePos, ListData + MaxRemovedTopIdx + 1, TailCount * sizeof(FUpdateNodeBase*));
				WritePos += TailCount;
			}
			Graph->UpdateNodeList.SetNum(WritePos, EAllowShrinking::No);
		}

		// Compact Nodes: Nodes[i]->SubGraphIndex == i by invariant so RemovedBits[i] is a direct
		// check with no pointer dereference. Only [MinRemovedSubIdx, MaxRemovedSubIdx] needs checking.
		{
			FUpdateNodeBase** NodesData = Graph->Nodes.GetData();
			int32 WritePos = MinRemovedSubIdx;
			for (int32 i = MinRemovedSubIdx; i <= MaxRemovedSubIdx; ++i)
			{
				if (!RemovedBits[i])
				{
					NodesData[WritePos++] = NodesData[i];
				}
			}
			const int32 TailCount = OldSize - (MaxRemovedSubIdx + 1);
			if (TailCount > 0)
			{
				FMemory::Memmove(NodesData + WritePos, NodesData + MaxRemovedSubIdx + 1, TailCount * sizeof(FUpdateNodeBase*));
				WritePos += TailCount;
			}
			Graph->Nodes.SetNum(WritePos, EAllowShrinking::No);
			Graph->NumberOfNodes = WritePos;
		}

		if (Graph->Nodes.IsEmpty())
		{
			SignaledGraphs.Remove(Graph);
			NonSignalableGraphs.Remove(Graph);
			SubGraphs.RemoveAll([Graph](const TUniquePtr<FExecutionSubGraph>& G) { return G.Get() == Graph; });
			continue;
		}

		// Rebuild SubGraphIndex for survivors.
		for (int32 i = 0; i < Graph->Nodes.Num(); i++)
		{
			Graph->Nodes[i]->SubGraphIndex = i;
		}

		// Rebuild TopologicalIndex for survivors.
		for (int32 i = 0; i < Graph->UpdateNodeList.Num(); i++)
		{
			Graph->UpdateNodeList[i]->TopologicalIndex = i;
		}

		// BFS connectivity check -- verifies all survivor-neighbors are mutually reachable in the
		// post-compaction graph. Exits as soon as all are found, skipping the rest of the subgraph.
		if (SurvivorNeighbors.Num() >= 2)
		{
			const int32 NumSurvivors = Graph->Nodes.Num();

			// Mark which positions are survivor-neighbors using post-compaction SubGraphIndex.
			TBitArray<> IsNeighbor;
			IsNeighbor.Init(false, NumSurvivors);
			for (FUpdateNodeBase* N : SurvivorNeighbors)
			{
				IsNeighbor[N->SubGraphIndex] = true;
			}

			TBitArray<> Visited;
			Visited.Init(false, NumSurvivors);
			Visited[SurvivorNeighbors[0]->SubGraphIndex] = true;

			TArray<FUpdateNodeBase*> Queue;
			Queue.Add(SurvivorNeighbors[0]);
			int32 NeighborsFound = 1;

			for (int32 QueueIdx = 0; QueueIdx < Queue.Num() && NeighborsFound < SurvivorNeighbors.Num(); ++QueueIdx)
			{
				FUpdateNodeBase* Current = Queue[QueueIdx];
				auto VisitNeighbor = [&](FUpdateNodeBase* Neighbor)
				{
					if (Neighbor->SubGraph == Graph
						&& (uint32)Neighbor->SubGraphIndex < (uint32)NumSurvivors
						&& Graph->Nodes[Neighbor->SubGraphIndex] == Neighbor
						&& !Visited[Neighbor->SubGraphIndex])
					{
						Visited[Neighbor->SubGraphIndex] = true;
						if (IsNeighbor[Neighbor->SubGraphIndex])
						{
							++NeighborsFound;
						}
						Queue.Add(Neighbor);
					}
				};
				for (FUpdateNodeBase* Neighbor : Current->Dependencies.RunBefore)
				{
					VisitNeighbor(Neighbor);
				}
				for (FUpdateNodeBase* Neighbor : Current->Dependencies.RunAfter)
				{
					VisitNeighbor(Neighbor);
				}
			}

			if (NeighborsFound < SurvivorNeighbors.Num())
			{
				// Removal split this subgraph -- fall back to non-incremental rebuild for now.
				// @todo-ec: partition UpdateNodeList by component preserving order instead.
				MarkSubGraphDirty(*Graph);
				continue;
			}
		}

		// Only successors of removed nodes (survivors whose RunAfter included a removed node) can
		// have stale bIsSignalable. Find the earliest such node in topological order so
		// PropagateSignalability can start there and use its dirty-tracking to stop early.
		// Also track whether any removed non-signalable head was removed -- that is the only case
		// where Graph->bIsSignalable can change without any successor's bIsSignalable changing.
		// TopologicalIndex is valid here -- rebuilt above before the BFS.
		int32 SignalabilityStartIndex = Graph->UpdateNodeList.Num();
		bool bAnyRemovedNonSignalableHead = false;
		TBitArray<> InitialChangedNodes;
		InitialChangedNodes.Init(false, Graph->UpdateNodeList.Num());
		for (FUpdateNodeBase* Node : RemovedNodes)
		{
			if (Node->Dependencies.RunAfter.IsEmpty() && !Node->bSignalable)
			{
				bAnyRemovedNonSignalableHead = true;
			}
			for (FUpdateNodeBase* Successor : Node->Dependencies.RunBefore)
			{
				if (Successor->SubGraph == Graph
					&& (uint32)Successor->SubGraphIndex < (uint32)Graph->Nodes.Num()
					&& Graph->Nodes[Successor->SubGraphIndex] == Successor)
				{
					SignalabilityStartIndex = FMath::Min(SignalabilityStartIndex, Successor->TopologicalIndex);
					InitialChangedNodes[Successor->TopologicalIndex] = true;
				}
			}
		}
		if (SignalabilityStartIndex < Graph->UpdateNodeList.Num())
		{
			PropagateSignalability(*Graph, SignalabilityStartIndex, &InitialChangedNodes);
			UpdateGraphSignalability(*Graph);
		}
		else if (bAnyRemovedNonSignalableHead)
		{
			UpdateGraphSignalability(*Graph);
		}
	}

	// Release all removed nodes from pools after subgraph structures are fully updated.
	for (FUpdateNodeBase* Node : PendingRemovals)
	{
		Node->SubGraph = nullptr;
		Node->bPendingRemove = false;
		ReleaseNodeResources(Node);
	}

	PendingRemovals.Reset();
	ConditionalValidate();
}

void FExecutionManager::AssignSubGraphs()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::AssignSubGraphs);

	//@todo-ec: A flood-fill generation index on each node could replace the SubGraph pointer clears
	// below, avoiding per-node writes for dirty nodes. Worth doing once the incremental path matures.

	// Partition existing subgraphs into clean (preserve as-is) and dirty (rebuild).
	// Clean subgraphs are guaranteed self-contained: TryIncrementalInsert marks all touched
	// subgraphs dirty whenever deps span across them. ClearRootNodeConnection dirtifies all
	// staging subgraphs whenever it dirtifies a non-staging subgraph, so no staging subgraph
	// can have edges into the dirty set when AssignSubGraphs runs.
	TArray<FUpdateNodeBase*> SignaledNodes;
	TArray<TUniquePtr<FExecutionSubGraph>> CleanSubGraphs;

	for (TUniquePtr<FExecutionSubGraph>& OwnedGraph : SubGraphs)
	{
		FExecutionSubGraph* Graph = OwnedGraph.Get();
		if (!Graph->bNeedReorder)
		{
			CleanSubGraphs.Add(MoveTemp(OwnedGraph));
		}
		else
		{
			// Back up signal state then clear SubGraph pointers so the flood-fill below can claim these nodes.
			// Staging subgraphs (and subgraphs freshly materialised from staging) never had
			// SignaledNode initialised -- guard on the actual array size.
			const bool bHasSignals = Graph->SignaledNode.Num() > 0;
			for (FUpdateNodeBase* Node : Graph->Nodes)
			{
				if (bHasSignals && Graph->SignaledNode[Node->SubGraphIndex])
					SignaledNodes.Add(Node);
				Node->SubGraph = nullptr;
			}
			// OwnedGraph (and the FExecutionSubGraph it owns) is destroyed here.
		}
	}

	// SubGraphs owns the heap allocations via TUniquePtr, so Reset() destroys dirty subgraphs.
	// SignaledGraphs and NonSignalableGraphs are non-owning aliases; clear them first.
	SignaledGraphs.Reset();
	NonSignalableGraphs.Reset();
	SubGraphs.Reset();

	// Re-register clean subgraphs and rebuild their slots in the signaled/non-signalable lists.
	for (TUniquePtr<FExecutionSubGraph>& OwnedGraph : CleanSubGraphs)
	{
		FExecutionSubGraph* Graph = OwnedGraph.Get();
		SubGraphs.Add(MoveTemp(OwnedGraph));
		if (Graph->bIsSignalable)
		{
			if (Graph->bIsSignaled)
				SignaledGraphs.Add(Graph);
		}
		else
		{
			NonSignalableGraphs.Add(Graph);
		}
	}

	// Flood fill from every node not yet assigned to a surviving clean subgraph.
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
			MarkSubGraphDirty(*Graph);
			Graph->NumberOfNodes = SubGraphIndex;
		}
	});

	for (FUpdateNodeBase* Node : SignaledNodes)
	{
		Node->SubGraph->SignaledNode[Node->SubGraphIndex] = true;
		Node->SubGraph->bIsSignaled = true; // will be cleared by topological sort if graph is no longer signalable
	}

}

void FExecutionManager::AssignTopologicalIndices(FExecutionSubGraph& Graph)
{
	for (int32 i = 0; i < Graph.UpdateNodeList.Num(); i++)
	{
		Graph.UpdateNodeList[i]->TopologicalIndex = i;
	}
}

void FExecutionManager::TryIncrementalInsert(FUpdateNodeBase& Node)
{
	// Strategy dispatch for inserting a newly resolved node without a full Tarjan rebuild.
	//
	// A -- no user deps: create a staging singleton. Root's subgraph is left untouched; staging
	//     subgraphs are materialised at Execute() time if never merged via D.
	// B -- all deps in one non-staging subgraph: compute window [lo, hi) from topological indices
	//     and splice in; O(n) index shift.
	// C -- all deps in one staging subgraph: append to Nodes, leave UpdateNodeList unmaterialised.
	// D -- deps span multiple subgraphs: Kahn-sort the touched graphs by the new node's cross-graph
	//     constraints, concatenate their lists in that order, insert at the resulting window.
	//     Materialises any staging graphs in the touched set. Falls back to E only if the
	//     cross-graph constraint DAG is cyclic or the merged window is contradictory.
	// E -- cycle detected or contradiction: set bNeedReorder on touched subgraphs only.
	//     AssignSubGraphs skips untouched graphs, so the rest of the execution graph is unchanged.

	if (!bIncrementalInsert)
	{
		// Dirty all existing subgraphs so that next execution does a full rebuild
		// Just setting the global bNeedReorder is not enough -- AssignSubGraphs skips subgraphs
		// whose bNeedReorder is false, which would leave new nodes unmerged into existing ones.
		// @todo-ec: we could instead track which subgraphs a node's deps touch at registration time
		// and only dirty those, limiting the rebuild to affected subgraphs even in non-incremental mode.
		for (const TUniquePtr<FExecutionSubGraph>& OwnedGraph : SubGraphs)
		{
			MarkSubGraphDirty(*OwnedGraph);
		}
		bNeedReorder = true;
		return;
	}

	// Root itself is the bootstrap node -- no incremental path exists until it's assigned to a subgraph.
	if (!Root.IsConnected())
	{
		bNeedReorder = true;
		return;
	}

	const FResolvedUpdateDependencies& Deps = Node.Dependencies;

	// Collect distinct subgraphs spanned by this node's deps (inline-allocated for the common case).
	TArray<FExecutionSubGraph*, TInlineAllocator<8>> TouchedSubGraphs;
	for (FUpdateNodeBase* Dep : Deps.RunAfter)
	{
		if (Dep->SubGraph)
		{
			TouchedSubGraphs.AddUnique(Dep->SubGraph);
		}
	}
	for (FUpdateNodeBase* Dep : Deps.RunBefore)
	{
		if (Dep->SubGraph)
		{
			TouchedSubGraphs.AddUnique(Dep->SubGraph);
		}
	}

	// ---- Strategy A: no user deps -- stage as singleton ----
	// The Root auto-edge is preserved in the dep graph so signalability detection (which
	// checks RunAfter.Num() == 0 to find head nodes) stays correct after materialisation.
	// We simply don't assign the node to Root's subgraph yet; it lives in a staging singleton
	// instead. At Execute() time, unmerged staging subgraphs mark Root's subgraph dirty so
	// AssignSubGraphs re-floods and pulls them in with the correct topology.
	if (TouchedSubGraphs.IsEmpty() ||
		(TouchedSubGraphs.Num() == 1 && Root.IsConnected() && TouchedSubGraphs[0] == Root.UpdateNode->SubGraph && Deps.RunBefore.IsEmpty()))
	{
		TUniquePtr<FExecutionSubGraph> NewGraph = MakeUnique<FExecutionSubGraph>();
		FExecutionSubGraph* Graph = NewGraph.Get();
		SubGraphs.Add(MoveTemp(NewGraph));
		Graph->bStaging = true;
		Graph->Nodes.Add(&Node);
		Node.SubGraph = Graph;
		Node.SubGraphIndex = 0;
		Node.TopologicalIndex = INDEX_NONE;
		Graph->NumberOfNodes = 1;
		return;
	}

	// ---- Strategy E guard: any touched subgraph already dirty ----
	// Don't try to insert incrementally into a subgraph that is queued for full rebuild;
	// let ReOrderNodesAndBreakCycles handle everything together.
	// ALL touched subgraphs must be marked dirty -- not just the one that triggered the guard.
	// If only the triggering subgraph is dirtied, this node is left with SubGraph == nullptr
	// while its deps in other touched subgraphs keep their SubGraph pointers, causing a
	// flood-fill conflict in AssignSubGraphs.
	//
	// Exception: when multiple graphs are touched (Strategy D path), a dirty staging graph is
	// NOT grounds for the guard -- D1 always materialises staging graphs in-place, so their
	// bNeedReorder is resolved as part of the merge. Exempting them avoids unnecessarily
	// dirtying the clean, fully-built graphs they share deps with.
	// When only one graph is touched (Strategy B/C path), Strategy D never runs, so a dirty
	// staging graph must still trigger the guard and let AssignSubGraphs handle the rebuild.
	const bool bMultipleGraphs = TouchedSubGraphs.Num() > 1;
	for (FExecutionSubGraph* Graph : TouchedSubGraphs)
	{
		const bool bStagingExempt = Graph->bStaging && bMultipleGraphs;
		if (Graph->bNeedReorder && !bStagingExempt)
		{
			for (FExecutionSubGraph* G : TouchedSubGraphs)
			{
				if (!G->bNeedReorder)
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::TryIncrementalInsert::FullReorderGraphAlreadyMarked);
					MarkSubGraphDirty(*G);
				}
			}
			return;
		}
	}

	// ---- Strategy B / C: all deps in a single subgraph ----
	if (TouchedSubGraphs.Num() == 1)
	{
		FExecutionSubGraph* Graph = TouchedSubGraphs[0];

		if (Graph->bStaging)
		{
			// Strategy C -- staging accumulation: the subgraph has not been materialised yet.
			// Just append; UpdateNodeList will be built when a non-staging dep forces a merge.
			Graph->Nodes.Add(&Node);
			Node.SubGraph = Graph;
			Node.SubGraphIndex = Graph->Nodes.Num() - 1;
			Node.TopologicalIndex = INDEX_NONE;
			Graph->NumberOfNodes++;
			return;
		}

		// Strategy B -- window insertion into a non-staging subgraph.
		// WindowLo: latest topological position among RunAfter deps (node must come *after* this).
		// WindowHi: earliest topological position among RunBefore deps (node must come *before* this).
		// Valid insertion range is (WindowLo, WindowHi), i.e. position WindowLo+1 up to WindowHi-1 inclusive.
		int32 WindowLo = -1;
		int32 WindowHi = Graph->UpdateNodeList.Num();

		for (FUpdateNodeBase* Dep : Deps.RunAfter)
		{
			if (Dep->SubGraph == Graph && Dep->TopologicalIndex != INDEX_NONE)
			{
				WindowLo = FMath::Max(WindowLo, Dep->TopologicalIndex);
			}
		}
		for (FUpdateNodeBase* Dep : Deps.RunBefore)
		{
			if (Dep->SubGraph == Graph && Dep->TopologicalIndex != INDEX_NONE)
			{
				WindowHi = FMath::Min(WindowHi, Dep->TopologicalIndex);
			}
		}

		if (WindowLo >= WindowHi)
		{
			// Inserting here would violate the ordering constraint -- cycle or contradiction.
			// Strategy E fallback: full rebuild of this subgraph.
			TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::TryIncrementalInsert::LikelyCycle);
			MarkSubGraphDirty(*Graph);
			return;
		}

		// Insert at WindowHi (the late end of the window) rather than WindowLo+1 (the early end).
		// This preserves the relative order of existing nodes already in the valid range,
		// since inserting early would displace them unnecessarily.
		const int32 InsertPos = WindowHi;
		Graph->UpdateNodeList.Insert(&Node, InsertPos);
		Node.TopologicalIndex = InsertPos;

		// Shift TopologicalIndex for all nodes that were displaced by the insertion.
		for (int32 i = InsertPos + 1; i < Graph->UpdateNodeList.Num(); i++)
		{
			Graph->UpdateNodeList[i]->TopologicalIndex = i;
		}

		Graph->Nodes.Add(&Node);
		Node.SubGraph = Graph;
		Node.SubGraphIndex = Graph->Nodes.Num() - 1;
		Graph->NumberOfNodes++;
		Graph->SignaledNode.Add(false);

		// Re-run signalability propagation from InsertPos onward.
		// Nodes before InsertPos are already correct; new node and displaced nodes may change.
		PropagateSignalability(*Graph, InsertPos);
		UpdateGraphSignalability(*Graph);
		return;
	}

	// ---- Strategy D: merge multiple subgraphs ----
	//
	// The new node bridges N currently-independent subgraphs. Because no prior cross-graph
	// ordering constraints existed between them, any interleaving of their UpdateNodeLists is
	// topologically valid -- we only need to respect the constraints the new node introduces.
	//
	// Steps:
	//   D1. Materialize any staging subgraphs (no UpdateNodeList yet).
	//   D2. Sort the N graphs: G_i must precede G_j if the new node has RunAfter in G_i AND
	//       RunBefore in G_j. Kahn's algorithm on this NxN DAG; if cyclic, fall back to E.
	//   D3. Compute merged [lo, hi) for the new node using per-graph base offsets (no mutation yet).
	//       If lo >= hi, fall back to E.
	//   D4. Commit: build merged UpdateNodeList + Nodes, re-index, absorb secondary graphs, update
	//       alias lists, re-run signalability propagation.
	//
	// Strategy E fallback (only for the touched subgraphs, never the whole graph):
	//   Marks just the touched graphs bNeedReorder. AssignSubGraphs skips untouched graphs, so
	//   the rest of the execution graph is unchanged.

	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::TryIncrementalInsert::MergeGraphs);

	const int32 NumGraphs = TouchedSubGraphs.Num();

	// ---- D1: Materialize staging subgraphs ----
	// Staging graphs have no UpdateNodeList yet. Materialize in topological order using only
	// edges internal to the staging graph (both endpoints share the same SubGraph pointer).
	// Cross-graph edges are irrelevant here -- handled by D2/D3/D4.
	// Cycle fallback: if Kahn stalls, append remaining nodes in registration order and let
	// the Tarjan pass in ReOrderNodesAndBreakCycles detect and report the cycle later.
	//
	// PropagateSignalability is run on each freshly materialized graph so that bIsSignalable
	// is valid for all nodes before D4. This preserves the invariant that lets D4 use InsertPos
	// as the start index: only the new node and its reachable successors need re-evaluation.
	for (FExecutionSubGraph* Graph : TouchedSubGraphs)
	{
		if (Graph->bStaging)
		{
			MaterializeStagingSubGraph(*Graph);
			PropagateSignalability(*Graph);
			// Migrate signals queued while this graph was staging. Must follow
			// PropagateSignalability so bIsSignalable is populated before Signal(Node).
			for (int32 i = SignaledConnectors.Num() - 1; i >= 0; --i)
			{
				FUpdateNodeBase* StagedNode = SignaledConnectors[i].UpdateNode;
				if (StagedNode && StagedNode->SubGraph == Graph)
				{
					SignaledConnectors.RemoveAtSwap(i);
					Signal(StagedNode);
				}
			}
		}
	}

	// Post-D1 cycle check: materialization can detect a cycle and mark the graph dirty.
	// The pre-D1 guard exempted staging graphs under the assumption that D1 always produces
	// a clean result. Re-check here so a cyclic absorbed graph doesn't silently discard its
	// dirty flag when Strategy D destroys it at the end of D4.
	for (FExecutionSubGraph* Graph : TouchedSubGraphs)
	{
		if (Graph->bNeedReorder)
		{
			for (FExecutionSubGraph* G : TouchedSubGraphs)
			{
				MarkSubGraphDirty(*G);
			}
			return;
		}
	}

	// ---- D2: Topological sort of touched subgraphs ----
	// Build a per-graph ordering DAG: edge G_i->G_j means G_i must precede G_j in the merged list.
	TMap<FExecutionSubGraph*, int32> GraphIndexMap;
	GraphIndexMap.Reserve(NumGraphs);
	for (int32 i = 0; i < NumGraphs; ++i)
		GraphIndexMap.Add(TouchedSubGraphs[i], i);

	TArray<TArray<int32>, TInlineAllocator<8>> GraphEdges;
	GraphEdges.SetNum(NumGraphs);
	TArray<int32, TInlineAllocator<8>> InDegree;
	InDegree.SetNumZeroed(NumGraphs);

	for (FUpdateNodeBase* BeforeDep : Deps.RunAfter)	// new node runs AFTER these
	{
		const int32* PredGraphIdx = GraphIndexMap.Find(BeforeDep->SubGraph);
		if (!PredGraphIdx)
		{
			continue;
		}
		for (FUpdateNodeBase* AfterDep : Deps.RunBefore)	// new node runs BEFORE these
		{
			const int32* SuccGraphIdx = GraphIndexMap.Find(AfterDep->SubGraph);
			if (!SuccGraphIdx || *SuccGraphIdx == *PredGraphIdx)
			{
				continue;
			}
			if (!GraphEdges[*PredGraphIdx].Contains(*SuccGraphIdx))
			{
				GraphEdges[*PredGraphIdx].Add(*SuccGraphIdx);
				InDegree[*SuccGraphIdx]++;
			}
		}
	}

	TArray<int32, TInlineAllocator<8>> Queue;
	for (int32 i = 0; i < NumGraphs; ++i)
	{
		if (InDegree[i] == 0)
		{
			Queue.Add(i);
		}
	}

	TArray<int32, TInlineAllocator<8>> SortedGraphIndices;
	SortedGraphIndices.Reserve(NumGraphs);
	while (Queue.Num() > 0)
	{
		const int32 CurrentGraphIdx = Queue.Pop(EAllowShrinking::No);
		SortedGraphIndices.Add(CurrentGraphIdx);
		for (int32 NextGraphIdx : GraphEdges[CurrentGraphIdx])
		{
			if (--InDegree[NextGraphIdx] == 0)
			{
				Queue.Add(NextGraphIdx);
			}
		}
	}

	if (SortedGraphIndices.Num() != NumGraphs)
	{
		// Cross-graph ordering is cyclic -- strategy E for just the touched subgraphs.
		TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::TryIncrementalInsert::MergeGraphs_CyclicFallback);
		for (FExecutionSubGraph* Graph : TouchedSubGraphs)
		{
			MarkSubGraphDirty(*Graph);
		}
		return;
	}

	// ---- D3: Compute merged [WindowLo, WindowHi) without mutating anything yet ----
	// Each graph's nodes occupy a contiguous block in the merged sequence starting at GraphBaseOffset[i].
	TArray<int32, TInlineAllocator<8>> GraphBaseOffset;
	GraphBaseOffset.SetNum(NumGraphs);
	int32 TotalNodes = 0;
	for (int32 GraphIdx : SortedGraphIndices)
	{
		GraphBaseOffset[GraphIdx] = TotalNodes;
		TotalNodes += TouchedSubGraphs[GraphIdx]->UpdateNodeList.Num();
	}

	int32 WindowLo = -1;
	int32 WindowHi = TotalNodes;
	for (FUpdateNodeBase* Dep : Deps.RunAfter)
	{
		if (const int32* GraphIdx = GraphIndexMap.Find(Dep->SubGraph))
		{
			WindowLo = FMath::Max(WindowLo, GraphBaseOffset[*GraphIdx] + Dep->TopologicalIndex);
		}
	}
	for (FUpdateNodeBase* Dep : Deps.RunBefore)
	{
		if (const int32* GraphIdx = GraphIndexMap.Find(Dep->SubGraph))
		{
			WindowHi = FMath::Min(WindowHi, GraphBaseOffset[*GraphIdx] + Dep->TopologicalIndex);
		}
	}

	if (WindowLo >= WindowHi)
	{
		// Merged ordering constraint is contradictory -- strategy E for just the touched subgraphs.
		TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::TryIncrementalInsert::MergeGraphs_ConflictFallback);
		for (FExecutionSubGraph* Graph : TouchedSubGraphs)
		{
			MarkSubGraphDirty(*Graph);
		}
		return;
	}

	// ---- D4: Commit the merge ----

	// Check for conflicting suspended-node state; at most one source graph may have one.
	// Two suspended graphs cannot be safely merged -- fall back to E.
	FUpdateNodeBase* InheritedSuspendedNode = nullptr;
	for (int32 GraphIdx : SortedGraphIndices)
	{
		FExecutionSubGraph* SrcGraph = TouchedSubGraphs[GraphIdx];
		if (SrcGraph->SuspendedNode)
		{
			if (InheritedSuspendedNode)
			{
				for (FExecutionSubGraph* Graph : TouchedSubGraphs)
				{
					MarkSubGraphDirty(*Graph);
				}
				return;
			}
			InheritedSuspendedNode = SrcGraph->SuspendedNode;
		}
	}

	const int32 InsertPos = WindowHi;
	FExecutionSubGraph* MergedGraph = TouchedSubGraphs[SortedGraphIndices[0]];

	// Build the merged UpdateNodeList in sorted-graph order, then insert the new node.
	TArray<FUpdateNodeBase*> MergedList;
	MergedList.Reserve(TotalNodes + 1);
	for (int32 GraphIdx : SortedGraphIndices)
	{
		for (FUpdateNodeBase* GraphNode : TouchedSubGraphs[GraphIdx]->UpdateNodeList)
		{
			MergedList.Add(GraphNode);
		}
	}
	MergedList.Insert(&Node, InsertPos);

	// Assign MergedGraph as the surviving graph; rebuild Nodes, TopologicalIndex/SubGraphIndex,
	// and signal state in one pass. OldSubGraph/OldSubGraphIndex are read before being overwritten.
	//
	// MergedGraph's own SignaledNode must be moved out first: Init() below would erase it before
	// the loop gets to read it for nodes that already lived in MergedGraph.
	MergedGraph->UpdateNodeList = MoveTemp(MergedList);
	MergedGraph->Nodes.Reset();
	MergedGraph->Nodes.Reserve(MergedGraph->UpdateNodeList.Num());
	TBitArray<> OldMergedSignaledNode = MoveTemp(MergedGraph->SignaledNode);
	MergedGraph->SignaledNode.Init(false, MergedGraph->UpdateNodeList.Num());
	bool bNewIsSignaled = false;
	for (FUpdateNodeBase* GraphNode : MergedGraph->UpdateNodeList)
	{
		FExecutionSubGraph* const OldSubGraph = GraphNode->SubGraph;
		const int32 OldSubGraphIndex = GraphNode->SubGraphIndex;
		const int32 NewIndex = MergedGraph->Nodes.Num();

		if (OldSubGraph)
		{
			const TBitArray<>& SourceSignaled = (OldSubGraph == MergedGraph)
				? OldMergedSignaledNode
				: OldSubGraph->SignaledNode;
			if (OldSubGraphIndex < SourceSignaled.Num() && SourceSignaled[OldSubGraphIndex])
			{
				MergedGraph->SignaledNode[NewIndex] = true;
				bNewIsSignaled = true;
			}
		}

		GraphNode->TopologicalIndex = NewIndex;
		GraphNode->SubGraph = MergedGraph;
		GraphNode->SubGraphIndex = NewIndex;
		MergedGraph->Nodes.Add(GraphNode);
	}
	MergedGraph->NumberOfNodes = MergedGraph->Nodes.Num();
	MergedGraph->bIsSignaled = bNewIsSignaled;
	MergedGraph->SuspendedNode = InheritedSuspendedNode;

	// Remove absorbed subgraphs from SubGraphs and alias lists.
	for (int32 k = 1; k < NumGraphs; ++k)
	{
		FExecutionSubGraph* Absorbed = TouchedSubGraphs[SortedGraphIndices[k]];
		SignaledGraphs.Remove(Absorbed);
		NonSignalableGraphs.Remove(Absorbed);
		SubGraphs.RemoveAll([Absorbed](const TUniquePtr<FExecutionSubGraph>& G) { return G.Get() == Absorbed; });
	}

	PropagateSignalability(*MergedGraph, InsertPos);
	UpdateGraphSignalability(*MergedGraph);

}

void FExecutionManager::ReOrderNodesAndBreakCycles()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::ReOrderNodesAndBreakCycles);

	// Materialise staging subgraphs that were never merged into a larger graph.
	// The Root auto-edge is still intact on these nodes, so Root's subgraph must also be
	// dirtied -- AssignSubGraphs will re-flood from Root and pull the staged nodes in.
	bool bHasUnmergedStagingGraphs = false;
	for (const TUniquePtr<FExecutionSubGraph>& OwnedGraph : SubGraphs)
	{
		if (OwnedGraph->bStaging)
		{
			OwnedGraph->bStaging = false;
			MarkSubGraphDirty(*OwnedGraph);
			bHasUnmergedStagingGraphs = true;
		}
	}
	if (bHasUnmergedStagingGraphs)
	{
		if (Root.IsConnected() && Root.UpdateNode->SubGraph)
		{
			MarkSubGraphDirty(*Root.UpdateNode->SubGraph);
		}
	}

	//@todo-ec investigate if we can isolate sections of the graph as "connection peninsulas" and do partial updates (phases with no outgoing connections would be a good 1st test) and concurrent update	if (bNeedReorder)
	if (bNeedReorder)
	{
		bool bDumpGraphs = false;

		TGuardValue GuardRebuildingGraph(bIsRebuildingGraph, true);

		// @todo-ec : Since we're doing SCC detection now, it's probably possible to skip this traversal
		AssignSubGraphs();

		// Build execution list for each Graph
		for (const TUniquePtr<FExecutionSubGraph>& OwnedGraph : SubGraphs)
		{
			FExecutionSubGraph* Graph = OwnedGraph.Get();
			//@todo-ec : Various optimizations still possible here to avoid allocations of temp buffers everytime we need it
			// need to consider tradeoffs before deciding, it's also possible to do index compaction on the nodes

			// skip unmodified graphs
			if (!Graph->bNeedReorder)
			{
				continue;
			}

			TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionManager::ReOrderNodesAndBreakCycles::SubGraph);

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

			// Reverse iterate through list to produce the topological sort.
			// UINT32_MAX is a Tarjan SCC group delimiter -- never a real node index (valid indices
			// are 0..GraphNumberOfNodes-1). Every node the DFS visits is added with its actual
			// SubGraphIndex, so every reachable node receives a valid TopologicalIndex here.
			// After this loop no node in a clean non-staging subgraph can carry INDEX_NONE.
			for (int Index = ReverseTSort.Num()-1; Index >= 0; Index--)
			{
				if (ReverseTSort[Index] != UINT32_MAX)
				{
					int32 NodeListIndex = Graph->UpdateNodeList.Add(Nodes[ReverseTSort[Index]]);
					Graph->UpdateNodeList[NodeListIndex]->TopologicalIndex = NodeListIndex;
				}
			}

			UpdateGraphSignalability(*Graph, &HeadNodes);
			PropagateSignalability(*Graph);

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
			UE_EXEC_CAPTURE_SCOPED(OnNodeExeStart(Node->Index), OnNodeExeEnd(Node->Index));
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
	UE_EXEC_CAPTURE_SCOPED(OnExecuteStart(DT), OnExecuteEnd());

	if (PendingOperations.Num())
	{
		TGuardValue<bool> Guard(bAllowContinuationReorders, true);
		ExecutePendingOperations();
	}
	FlushPendingRemovals();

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
		FlushPendingRemovals();
	}

	return bAllGraphHaveFinishExecuting;
}

bool FExecutionManager::CanBeContinued(FUpdateConnectorRef FromConnector)
{
	FUpdateNodeBase* FromNode = ((FUpdateConnector&)FromConnector).UpdateNode;
	checkf(FromNode, TEXT("Expecting a update node to continue on"));
	checkf(FromNode->Type == FUpdateNodeBase::Continuation, TEXT("Expecting a continuation update node to continue on"));

	const FExecutionSubGraph* FromGraph = FromNode->SubGraph;

	if (FromGraph && !FromGraph->bIsSignalable && !FromGraph->bStaging)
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
	UE_EXEC_CAPTURE_SCOPED(OnContinueStart(FromConnector, DT), OnContinueEnd());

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
	if (!GraphFile)
	{
		UE_LOG(LogExecutionManager, Warning, TEXT("DumpGraphs: failed to open ExecutionGraph.dot for writing"));
		return;
	}

	GraphFile->Logf(TEXT("digraph ExecutionManager"));
	GraphFile->Logf(TEXT("{"));
	GraphFile->Logf(TEXT("    compound = true;"));
	GraphFile->Logf(TEXT("    newrank = true;"));

	auto DumpNode = [&GraphFile](FUpdateNodeBase* Node)
	{
		const TCHAR* Shape = TEXT("box");
		FString Name = Node->GetName();

		//@todo-ec : Change API to force providing a name? Or figure a way to extract an interesting one from the provided data.
		// Use ptr when there's no name...
		if (Name.IsEmpty())
		{
			Name = FString::Printf(TEXT("Node_%p"), Node);
		}

		switch (Node->Type)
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
	};

	auto DumpEdges = [&GraphFile](FUpdateNodeBase* Node)
	{
		for (FUpdateNodeBase* DependantNode : Node->Dependencies.RunBefore)
		{
			GraphFile->Logf(TEXT("    node%p -> node%p"), Node, DependantNode);
		}
	};

	if (bIsRebuildingGraph)
	{
		// Subgraph assignment is in flux -- iterate all nodes directly to avoid stale SubGraph pointers.
		ForAllNodes([&](FUpdateNodeBase& Node) { DumpNode(&Node); });
		ForAllNodes([&](FUpdateNodeBase& Node) { DumpEdges(&Node); });
	}
	else
	{
		for (const TUniquePtr<FExecutionSubGraph>& Graph : SubGraphs)
		{
			GraphFile->Logf(TEXT("    subgraph"));
			GraphFile->Logf(TEXT("    {"));
			for (FUpdateNodeBase* Node : Graph->UpdateNodeList)
				DumpNode(Node);
			GraphFile->Logf(TEXT("    }"));
		}

		for (const TUniquePtr<FExecutionSubGraph>& Graph : SubGraphs)
		{
			for (FUpdateNodeBase* Node : Graph->UpdateNodeList)
				DumpEdges(Node);
		}
	}

	GraphFile->Logf(TEXT("}"));

	GraphFile->Close();
	delete GraphFile;

}
