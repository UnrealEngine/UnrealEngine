// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ExecutionManagerCapture.h"
#include "ExecCaptureReplayProxy.h"
#include "ExecutionManager.h"
#include "ExecutionSubGraph.h"

#if UE_ENABLE_EXECUTIONMANAGER_CAPTURE

#include "ExecutionSubsystem.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/NameTypes.h"

static constexpr uint32 GCaptureFileMagic   = 0x45584543u;	// "EXEC"
static constexpr uint32 GCaptureFileVersion = 3u;	// v3: Signaling/SignaledBy deps, continuation bStandAlone, graph link nodes

//----------------------------------------------------------------------//
// FExecutionCaptureRecorder: serialization helpers
//----------------------------------------------------------------------//

uint32 FExecutionCaptureRecorder::NodeIdOf(const FUpdateConnector& C)
{
	return C.UpdateNode ? C.UpdateNode->Index : INDEX_NONE;
}

void FExecutionCaptureRecorder::SerializeDepIds(FArchive& Ar, const FUpdateDependencies& Deps,
	TArray<uint32>& OutRunAfter, TArray<uint32>& OutRunBefore, TArray<uint32>& OutSignaling, TArray<uint32>& OutSignaledBy)
{
	for (const FUpdateConnectorWeak& C : Deps.RunAfter)
	{
		if (C.UpdateNode && C.UpdateNode->Index != INDEX_NONE)
		{
			OutRunAfter.Add(C.UpdateNode->Index);
		}
	}
	for (const FUpdateConnectorWeak& C : Deps.RunBefore)
	{
		if (C.UpdateNode && C.UpdateNode->Index != INDEX_NONE)
		{
			OutRunBefore.Add(C.UpdateNode->Index);
		}
	}
	for (const FUpdateConnectorWeak& C : Deps.Signaling)
	{
		if (C.UpdateNode && C.UpdateNode->Index != INDEX_NONE)
		{
			OutSignaling.Add(C.UpdateNode->Index);
		}
	}
	for (const FUpdateConnectorWeak& C : Deps.SignaledBy)
	{
		if (C.UpdateNode && C.UpdateNode->Index != INDEX_NONE)
		{
			OutSignaledBy.Add(C.UpdateNode->Index);
		}
	}
	Ar << OutRunAfter;
	Ar << OutRunBefore;
	Ar << OutSignaling;
	Ar << OutSignaledBy;
}

void FExecutionCaptureRecorder::WriteDeps(FArchive& Ar, const FUpdateDependencies& Deps)
{
	TArray<uint32> RunAfter, RunBefore, Signaling, SignaledBy;
	SerializeDepIds(Ar, Deps, RunAfter, RunBefore, Signaling, SignaledBy);
}

void FExecutionCaptureRecorder::WriteEventType(FArchive& Ar, EExecCaptureEvent Type)
{
	uint8 TypeByte = static_cast<uint8>(Type);
	Ar << TypeByte;
}

//----------------------------------------------------------------------//
// FExecutionCapturePlayer: serialization helpers
//----------------------------------------------------------------------//

void FExecutionCapturePlayer::ReadDeps(FArchive& Ar, FSerializedDeps& Out)
{
	Ar << Out.RunAfter;
	Ar << Out.RunBefore;
	Ar << Out.Signaling;
	Ar << Out.SignaledBy;
}

void FExecutionCapturePlayer::ReadEventRecord(FArchive& Ar, FEventRecord& Event)
{
	uint8 TypeByte = 0;
	Ar << TypeByte;
	Event.Type = static_cast<EExecCaptureEvent>(TypeByte);

	switch (Event.Type)
	{
		case EExecCaptureEvent::RegisterSyncNode:
		{
			FString EvNameStr;
			Ar << EvNameStr;
			Event.Name = FName(*EvNameStr);
			Ar << Event.bSignalable;
			ReadDeps(Ar, Event.Deps);
			Ar << Event.OutNodeId;
			break;
		}
		case EExecCaptureEvent::RegisterFunction:
		{
			FString EvNameStr;
			Ar << EvNameStr;
			Event.Name = FName(*EvNameStr);
			ReadDeps(Ar, Event.Deps);
			Ar << Event.Interval;
			Ar << Event.OutNodeId;
			break;
		}
		case EExecCaptureEvent::RegisterObjectFunction:
		{
			FString EvNameStr;
			Ar << EvNameStr;
			Event.Name = FName(*EvNameStr);
			ReadDeps(Ar, Event.Deps);
			Ar << Event.Interval;
			Ar << Event.MaxThreadWidth;
			Ar << Event.OutNodeId;
			break;
		}
		case EExecCaptureEvent::RegisterContinuation:
		{
			FString EvNameStr;
			Ar << EvNameStr;
			Event.Name = FName(*EvNameStr);
			Ar << Event.bStandAlone;
			ReadDeps(Ar, Event.Deps);
			Ar << Event.OutNodeId;
			break;
		}
		case EExecCaptureEvent::RegisterGraphLink:
		{
			FString EvNameStr;
			Ar << EvNameStr;
			Event.Name = FName(*EvNameStr);
			Ar << Event.OtherNodeId;	// linked stand alone continuation
			ReadDeps(Ar, Event.Deps);
			Ar << Event.OutNodeId;
			break;
		}
		case EExecCaptureEvent::Unregister:
		case EExecCaptureEvent::Signal:
			Ar << Event.NodeId;
			break;
		case EExecCaptureEvent::RunAfter:
		case EExecCaptureEvent::RunBefore:
			Ar << Event.NodeId;
			Ar << Event.OtherNodeId;
			break;
		case EExecCaptureEvent::ExecuteStart:
			Ar << Event.DT;
			Ar << Event.ExecSeq;
			break;
		case EExecCaptureEvent::ExecuteEnd:
		case EExecCaptureEvent::ContinueEnd:
			break;
		case EExecCaptureEvent::ContinueStart:
			Ar << Event.NodeId;	// FromNodeId
			Ar << Event.DT;
			Ar << Event.ExecSeq;
			break;
		case EExecCaptureEvent::NodeExeStart:
			Ar << Event.NodeId;
			Ar << Event.ExecSeq;
			break;
		case EExecCaptureEvent::NodeExeEnd:
			Ar << Event.NodeId;
			break;
		default:
			ensureMsgf(false, TEXT("ExecutionCapture: unknown event type %u during load"), (uint32)TypeByte);
			break;
	}
}

//----------------------------------------------------------------------//
// FExecutionCaptureRecorder
//----------------------------------------------------------------------//

FExecutionCaptureRecorder::~FExecutionCaptureRecorder()
{
	if (Archive)
	{
		if (OwningManager)
		{
			OwningManager->CaptureRecorder = nullptr;
		}
		Archive->Flush();
		Archive->Close();
		delete Archive;
		Archive = nullptr;
	}
}

void FExecutionCaptureRecorder::DetachFromManager()
{
	OwningManager = nullptr;
}

void FExecutionCaptureRecorder::StartCapture(FExecutionManager& Manager, const FString& FilePath)
{
	if (IsActive())
	{
		StopCapture();
	}

	Archive = IFileManager::Get().CreateFileWriter(*FilePath, 0);
	if (!Archive)
	{
		UE_LOGF(LogExecutionManager, Error, "ExecutionCapture: failed to open '%ls' for writing", *FilePath);
		return;
	}

	uint32 Magic   = GCaptureFileMagic;
	uint32 Version = GCaptureFileVersion;
	*Archive << Magic;
	*Archive << Version;

	WriteSnapshot(Manager);

	// Signals fired before capture start but not yet consumed exist only as manager state
	// (deferred connectors + per-graph signaled bits); the snapshot has no field for them.
	// Emit them as ordinary Signal events at the head of the stream: on replay they defer
	// (the nodes are freshly registered) and deliver at the first Execute, mirroring the
	// captured session.
	for (const FUpdateConnectorWeak& PendingSignal : Manager.SignaledConnectors)
	{
		if (PendingSignal.UpdateNode)
		{
			OnSignal(PendingSignal);
		}
	}
	for (const TUniquePtr<FExecutionSubGraph>& Graph : Manager.SubGraphs)
	{
		if (Graph->bStaging || Graph->SignaledNode.Num() == 0)
		{
			continue;
		}
		for (FUpdateNodeBase* Node : Graph->Nodes)
		{
			// Only inherently signalable nodes (explicitly signalable or signal-gated, whose kept
			// bits are re-signalable): transitively signaled bits are regenerated by the Signal
			// recursion when these deliver.
			if (Node->IsInherentlySignalable() && !Node->bPendingRemove &&
				Graph->SignaledNode.IsValidIndex(static_cast<int32>(Node->SubGraphIndex)) &&
				Graph->SignaledNode[Node->SubGraphIndex])
			{
				OnSignal(FUpdateConnectorWeak(*Node));
			}
		}
	}

	ExecSequenceNumber       = 0;
	ExecutionDepth           = 0;
	NodeWindowDepth          = 0;
	OwningManager            = &Manager;
	Manager.CaptureRecorder  = this;
}

void FExecutionCaptureRecorder::StopCapture()
{
	if (OwningManager)
	{
		OwningManager->CaptureRecorder = nullptr;
		OwningManager = nullptr;
	}
	if (Archive)
	{
		Archive->Flush();
		Archive->Close();
		delete Archive;
		Archive = nullptr;
	}
}

void FExecutionCaptureRecorder::WriteSnapshot(const FExecutionManager& Manager)
{
	auto IsLiveNode = [](const FUpdateNodeBase& N)
	{
		// Pending-remove nodes are logically dead: their Unregister happened before the capture
		// started, so no event in the stream will ever remove them; snapshotting them would
		// leak them into the replay forever.
		return N.Index != INDEX_NONE && N.Type != FUpdateNodeBase::Invalid && !N.bPendingRemove;
	};

	// Write one record per live node. We iterate each pool separately so we
	// can write the correct NodeType tag without inspecting the base class.
	auto WriteNodeBase = [](FArchive& Ar, const FUpdateNodeBase& N, uint8 TypeTag, FName Name, float Interval, uint8 MaxThreadWidth, bool bStandAlone = false, uint32 LinkedNodeId = static_cast<uint32>(INDEX_NONE))
	{
		uint32 NodeId = N.Index;
		bool bSignalable   = N.bSignalable;
		bool bIsSignalable = N.bIsSignalable;
		// FArchive::operator<<(FName&) is a no-op in the base class (FArchiveFileWriter
		// does not override it). Serialize explicitly as FString so the file format is
		// compatible with FMemoryArchive's string-based FName representation on the read side.
		FString NameStr = Name.ToString();
		Ar << NodeId;
		Ar << TypeTag;
		Ar << NameStr;
		Ar << bSignalable;
		Ar << bIsSignalable;
		Ar << bStandAlone;
		Ar << LinkedNodeId;
		Ar << Interval;
		Ar << MaxThreadWidth;
		// Serialize resolved deps as node IDs
		TArray<uint32> RunAfter, RunBefore, Signaling, SignaledBy;
		for (FUpdateNodeBase* Dep : N.Dependencies.RunAfter)
		{
			if (Dep && Dep->Index != INDEX_NONE)
			{
				RunAfter.Add(Dep->Index);
			}
		}
		for (FUpdateNodeBase* Dep : N.Dependencies.RunBefore)
		{
			if (Dep && Dep->Index != INDEX_NONE)
			{
				RunBefore.Add(Dep->Index);
			}
		}
		for (FUpdateNodeBase* Dep : N.Dependencies.Signaling)
		{
			if (Dep && Dep->Index != INDEX_NONE)
			{
				Signaling.Add(Dep->Index);
			}
		}
		for (FUpdateNodeBase* Dep : N.Dependencies.SignaledBy)
		{
			if (Dep && Dep->Index != INDEX_NONE)
			{
				SignaledBy.Add(Dep->Index);
			}
		}
		Ar << RunAfter;
		Ar << RunBefore;
		Ar << Signaling;
		Ar << SignaledBy;
	};

	// Serialize the Root node's ID so the player can map captured deps to the fresh manager's
	// own Root rather than re-registering a duplicate. Root is excluded from the node list below.
	const FUpdateNodeBase* RootNode = Manager.Root.UpdateNode;
	uint32 RootNodeId = RootNode ? static_cast<uint32>(RootNode->Index) : INDEX_NONE;
	*Archive << RootNodeId;

	auto IsRootNode = [RootNode](const FUpdateNodeBase& N) { return &N == RootNode; };

	uint32 NodeCount = 0;
	for (int32 i = 0; i < Manager.SyncNodes.Num(); ++i)
	{
		if (IsLiveNode(Manager.SyncNodes[i]) && !IsRootNode(Manager.SyncNodes[i]))
		{
			++NodeCount;
		}
	}
	for (int32 i = 0; i < Manager.UpdateNodes.Num(); ++i)
	{
		if (IsLiveNode(Manager.UpdateNodes[i]))
		{
			++NodeCount;
		}
	}
	for (int32 i = 0; i < Manager.UObjectUpdateNodes.Num(); ++i)
	{
		if (IsLiveNode(Manager.UObjectUpdateNodes[i]))
		{
			++NodeCount;
		}
	}
	for (int32 i = 0; i < Manager.ContinuationNodes.Num(); ++i)
	{
		if (IsLiveNode(Manager.ContinuationNodes[i]))
		{
			++NodeCount;
		}
	}
	for (int32 i = 0; i < Manager.GraphLinkNodes.Num(); ++i)
	{
		if (IsLiveNode(Manager.GraphLinkNodes[i]))
		{
			++NodeCount;
		}
	}
	*Archive << NodeCount;

	for (int32 i = 0; i < Manager.SyncNodes.Num(); ++i)
	{
		const FUpdateSyncNode& N = Manager.SyncNodes[i];
		if (!IsLiveNode(N) || IsRootNode(N))
		{
			continue;
		}
		WriteNodeBase(*Archive, N, static_cast<uint8>(FUpdateNodeBase::Sync), N.Name, 0.0f, 1);
	}
	for (int32 i = 0; i < Manager.UpdateNodes.Num(); ++i)
	{
		const FUpdateNode& N = Manager.UpdateNodes[i];
		if (!IsLiveNode(N))
		{
			continue;
		}
		WriteNodeBase(*Archive, N, static_cast<uint8>(FUpdateNodeBase::Function), FName(), N.Interval.Interval, 1);
	}
	for (int32 i = 0; i < Manager.UObjectUpdateNodes.Num(); ++i)
	{
		const FUObjectUpdateNode& N = Manager.UObjectUpdateNodes[i];
		if (!IsLiveNode(N))
		{
			continue;
		}
		WriteNodeBase(*Archive, N, static_cast<uint8>(FUpdateNodeBase::Object), FName(), N.Objects.IsEmpty() ? 0.0f : N.Objects[0].Interval.Interval, N.MaxThreadWidth);
	}
	for (int32 i = 0; i < Manager.ContinuationNodes.Num(); ++i)
	{
		const FContinuationNode& N = Manager.ContinuationNodes[i];
		if (!IsLiveNode(N))
		{
			continue;
		}
		WriteNodeBase(*Archive, N, static_cast<uint8>(FUpdateNodeBase::Continuation), N.Name, 0.0f, 1, N.bStandAlone);
	}
	for (int32 i = 0; i < Manager.GraphLinkNodes.Num(); ++i)
	{
		const FGraphLinkNode& N = Manager.GraphLinkNodes[i];
		if (!IsLiveNode(N))
		{
			continue;
		}
		// A stale target (released, possibly recycled slot) must not serialize a reusable id
		WriteNodeBase(*Archive, N, static_cast<uint8>(FUpdateNodeBase::GraphLink), N.Name, 0.0f, 1, false,
			N.LinkedContinuation.IsActive() ? NodeIdOf(N.LinkedContinuation) : static_cast<uint32>(INDEX_NONE));
	}
}

void FExecutionCaptureRecorder::OnRegisterSyncNode(FName Name, bool bSignalable, const FUpdateDependencies& Deps, const FUpdateConnector& Connector)
{
	if (!Archive)
	{
		return;
	}
	WriteEventType(*Archive, EExecCaptureEvent::RegisterSyncNode);
	FString NameStr = Name.ToString();
	*Archive << NameStr;
	*Archive << bSignalable;
	WriteDeps(*Archive, Deps);
	uint32 ConnectorId = NodeIdOf(Connector);
	*Archive << ConnectorId;
}

void FExecutionCaptureRecorder::OnRegisterFunction(FName Name, const FUpdateDependencies& Deps, float Interval, const FUpdateConnector& Connector)
{
	if (!Archive)
	{
		return;
	}
	WriteEventType(*Archive, EExecCaptureEvent::RegisterFunction);
	FString NameStr = Name.ToString();
	*Archive << NameStr;
	WriteDeps(*Archive, Deps);
	*Archive << Interval;
	uint32 ConnectorId = NodeIdOf(Connector);
	*Archive << ConnectorId;
}

void FExecutionCaptureRecorder::OnRegisterObjectFunction(FName Name, const FUpdateDependencies& Deps, float Interval, uint8 MaxThreadWidth, const FUpdateConnector& Connector)
{
	if (!Archive)
	{
		return;
	}
	WriteEventType(*Archive, EExecCaptureEvent::RegisterObjectFunction);
	FString NameStr = Name.ToString();
	*Archive << NameStr;
	WriteDeps(*Archive, Deps);
	*Archive << Interval;
	*Archive << MaxThreadWidth;
	uint32 ConnectorId = NodeIdOf(Connector);
	*Archive << ConnectorId;
}

void FExecutionCaptureRecorder::OnRegisterContinuation(FName Name, bool bStandAlone, const FUpdateDependencies& Deps, const FUpdateConnector& Connector)
{
	if (!Archive)
	{
		return;
	}
	WriteEventType(*Archive, EExecCaptureEvent::RegisterContinuation);
	FString NameStr = Name.ToString();
	*Archive << NameStr;
	*Archive << bStandAlone;
	WriteDeps(*Archive, Deps);
	uint32 ConnectorId = NodeIdOf(Connector);
	*Archive << ConnectorId;
}

void FExecutionCaptureRecorder::OnRegisterGraphLink(FName Name, const FUpdateConnector& LinkedContinuation, const FUpdateDependencies& Deps, const FUpdateConnector& Connector)
{
	if (!Archive)
	{
		return;
	}
	WriteEventType(*Archive, EExecCaptureEvent::RegisterGraphLink);
	FString NameStr = Name.ToString();
	*Archive << NameStr;
	uint32 LinkedId = NodeIdOf(LinkedContinuation);
	*Archive << LinkedId;
	WriteDeps(*Archive, Deps);
	uint32 ConnectorId = NodeIdOf(Connector);
	*Archive << ConnectorId;
}

void FExecutionCaptureRecorder::OnUnregister(const FUpdateConnector& Connector)
{
	if (!Archive || IsMachineReinvocation())
	{
		return;
	}
	uint32 Id = NodeIdOf(Connector);
	// Unregister on an unconnected connector is a no-op in the manager (it early-outs before
	// doing anything); recording it would replay as an unresolvable INDEX_NONE event.
	if (Id == static_cast<uint32>(INDEX_NONE))
	{
		return;
	}
	WriteEventType(*Archive, EExecCaptureEvent::Unregister);
	*Archive << Id;
}

void FExecutionCaptureRecorder::OnRunAfter(const FUpdateConnector& Node, const FUpdateConnector& After)
{
	if (!Archive || IsMachineReinvocation())
	{
		return;
	}
	WriteEventType(*Archive, EExecCaptureEvent::RunAfter);
	uint32 NodeId  = NodeIdOf(Node);
	uint32 AfterId = NodeIdOf(After);
	*Archive << NodeId;
	*Archive << AfterId;
}

void FExecutionCaptureRecorder::OnRunBefore(const FUpdateConnector& Node, const FUpdateConnector& Before)
{
	if (!Archive || IsMachineReinvocation())
	{
		return;
	}
	WriteEventType(*Archive, EExecCaptureEvent::RunBefore);
	uint32 NodeId    = NodeIdOf(Node);
	uint32 BeforeId  = NodeIdOf(Before);
	*Archive << NodeId;
	*Archive << BeforeId;
}

void FExecutionCaptureRecorder::OnSignal(const FUpdateConnector& Connector)
{
	if (!Archive || IsMachineReinvocation())
	{
		return;
	}
	WriteEventType(*Archive, EExecCaptureEvent::Signal);
	uint32 Id = NodeIdOf(Connector);
	*Archive << Id;
}

void FExecutionCaptureRecorder::OnExecuteStart(float DT)
{
	if (!Archive)
	{
		return;
	}
	++ExecutionDepth;
	++ExecSequenceNumber;
	WriteEventType(*Archive, EExecCaptureEvent::ExecuteStart);
	*Archive << DT;
	*Archive << ExecSequenceNumber;
}

void FExecutionCaptureRecorder::OnExecuteEnd()
{
	if (!Archive)
	{
		return;
	}
	--ExecutionDepth;
	WriteEventType(*Archive, EExecCaptureEvent::ExecuteEnd);
}

void FExecutionCaptureRecorder::OnContinueStart(const FUpdateConnector& FromConnector, float DT)
{
	if (!Archive)
	{
		return;
	}
	++ExecutionDepth;
	++ExecSequenceNumber;
	WriteEventType(*Archive, EExecCaptureEvent::ContinueStart);
	uint32 FromId = NodeIdOf(FromConnector);
	*Archive << FromId;
	*Archive << DT;
	*Archive << ExecSequenceNumber;
}

void FExecutionCaptureRecorder::OnContinueEnd()
{
	if (!Archive)
	{
		return;
	}
	--ExecutionDepth;
	WriteEventType(*Archive, EExecCaptureEvent::ContinueEnd);
}

void FExecutionCaptureRecorder::OnNodeExeStart(uint32 NodeId)
{
	if (!Archive)
	{
		return;
	}
	++NodeWindowDepth;
	WriteEventType(*Archive, EExecCaptureEvent::NodeExeStart);
	*Archive << NodeId;
	*Archive << ExecSequenceNumber;
}

void FExecutionCaptureRecorder::OnNodeExeEnd(uint32 NodeId)
{
	if (!Archive)
	{
		return;
	}
	--NodeWindowDepth;
	WriteEventType(*Archive, EExecCaptureEvent::NodeExeEnd);
	*Archive << NodeId;
}

//----------------------------------------------------------------------//
// FExecutionCapturePlayer: Loading
//----------------------------------------------------------------------//

bool FExecutionCapturePlayer::Load(const FString& FilePath)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionCapturePlayer::Load);

	Nodes.Reset();
	Events.Reset();

	TArray<uint8> FileData;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionCapturePlayer::Load::ReadFile);
		if (!FFileHelper::LoadFileToArray(FileData, *FilePath))
		{
			UE_LOGF(LogExecutionManager, Error, "ExecutionCapture: failed to read '%ls'", *FilePath);
			return false;
		}
	}

	FMemoryReader Ar(FileData);

	uint32 Magic = 0;
	uint32 Version = 0;
	Ar << Magic;
	Ar << Version;

	if (Magic != GCaptureFileMagic)
	{
		UE_LOGF(LogExecutionManager, Error, "ExecutionCapture: bad magic in '%ls'", *FilePath);
		return false;
	}
	if (Version != GCaptureFileVersion)
	{
		UE_LOGF(LogExecutionManager, Error, "ExecutionCapture: version mismatch in '%ls' (got %u, expected %u)", *FilePath, Version, GCaptureFileVersion);
		return false;
	}

	// Read snapshot
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionCapturePlayer::Load::Snapshot);
		Ar << CapturedRootNodeId;
		uint32 NodeCount = 0;
		Ar << NodeCount;
		Nodes.Reserve(NodeCount);
		for (uint32 i = 0; i < NodeCount; ++i)
		{
			FNodeRecord& Rec = Nodes.AddDefaulted_GetRef();
			FString RecNameStr;
			Ar << Rec.NodeId;
			Ar << Rec.NodeType;
			Ar << RecNameStr;
			Rec.Name = FName(*RecNameStr);
			Ar << Rec.bSignalable;
			Ar << Rec.bIsSignalable;
			Ar << Rec.bStandAlone;
			Ar << Rec.LinkedNodeId;
			Ar << Rec.Interval;
			Ar << Rec.MaxThreadWidth;
			Ar << Rec.Deps.RunAfter;
			Ar << Rec.Deps.RunBefore;
			Ar << Rec.Deps.Signaling;
			Ar << Rec.Deps.SignaledBy;
		}
	}

	// Read event stream.
	// Guard on !Ar.IsError(): FMemoryReader stops advancing Offset when it hits an error,
	// so AtEnd() would never become true and the loop would spin forever.
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionCapturePlayer::Load::Events);
		while (!Ar.AtEnd() && !Ar.IsError())
		{
			FEventRecord& Ev = Events.AddDefaulted_GetRef();
			ReadEventRecord(Ar, Ev);
			if (Ar.IsError())
			{
				Events.Pop(EAllowShrinking::No);	// discard the partially-read record
			}
		}
	}

	return !Ar.IsError();
}

//----------------------------------------------------------------------//
// FExecutionCapturePlayer: Replay
//----------------------------------------------------------------------//

// Unresolved ids are silently dropped: edges are stored bidirectionally on both nodes, so a
// dropped RunAfter/RunBefore/Signaling edge is restored when the other endpoint registers and
// declares its side. SignaledBy is the exception - the worklist in ReplaySnapshot defers a
// node's registration until its declared signal sources resolve.
FUpdateDependencies FExecutionCapturePlayer::BuildDeps(const FSerializedDeps& Deps) const
{
	FUpdateDependencies Result;
	for (uint32 Id : Deps.RunAfter)
	{
		if (const FUpdateConnector* C = ConnectorMap.Find(Id))
		{
			Result.RunAfter.Add(FUpdateConnectorWeak(*C));
		}
	}
	for (uint32 Id : Deps.RunBefore)
	{
		if (const FUpdateConnector* C = ConnectorMap.Find(Id))
		{
			Result.RunBefore.Add(FUpdateConnectorWeak(*C));
		}
	}
	for (uint32 Id : Deps.Signaling)
	{
		if (const FUpdateConnector* C = ConnectorMap.Find(Id))
		{
			Result.Signaling.Add(FUpdateConnectorWeak(*C));
		}
	}
	for (uint32 Id : Deps.SignaledBy)
	{
		if (const FUpdateConnector* C = ConnectorMap.Find(Id))
		{
			Result.SignaledBy.Add(FUpdateConnectorWeak(*C));
		}
	}
	return Result;
}

void FExecutionCapturePlayer::PreprocessEventBatches()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionCapturePlayer::PreprocessEventBatches);
	NodeEventBatches.Reset();

	// Graph links nest execution windows: the link's window stays open while every node of the
	// linked graph runs its own window inside it (see RunLinkedGraph). Events attribute to the
	// innermost open window. Events whose innermost window belongs to a graph link are machine
	// generated (links run no user code) and regenerate during the replay's own link runs, so
	// they are not batched.
	// Link-ness is tracked temporally: node ids recycle mid-capture (see AddConnectorMapping), so
	// an id is a link only from its RegisterGraphLink until another registration or an unregister
	// takes it over (the former also covers unregisters the recorder suppressed).
	TSet<uint32> CurrentLinkIds;
	for (const FNodeRecord& Rec : Nodes)
	{
		if (static_cast<FUpdateNodeBase::NodeType>(Rec.NodeType) == FUpdateNodeBase::GraphLink)
		{
			CurrentLinkIds.Add(Rec.NodeId);
		}
	}

	TArray<uint32, TInlineAllocator<4>> OpenWindows;

	for (const FEventRecord& Ev : Events)
	{
		switch (Ev.Type)
		{
			case EExecCaptureEvent::RegisterGraphLink:
				CurrentLinkIds.Add(Ev.OutNodeId);
				break;
			case EExecCaptureEvent::RegisterSyncNode:
			case EExecCaptureEvent::RegisterFunction:
			case EExecCaptureEvent::RegisterObjectFunction:
			case EExecCaptureEvent::RegisterContinuation:
				CurrentLinkIds.Remove(Ev.OutNodeId);
				break;
			case EExecCaptureEvent::Unregister:
				CurrentLinkIds.Remove(Ev.NodeId);
				break;
			default:
				break;
		}

		switch (Ev.Type)
		{
			case EExecCaptureEvent::ExecuteStart:
			case EExecCaptureEvent::ContinueStart:
				break;

			case EExecCaptureEvent::NodeExeStart:
			{
				NodeEventBatches.FindOrAdd(Ev.NodeId).AddDefaulted_GetRef().ExecSeq = Ev.ExecSeq;
				OpenWindows.Add(Ev.NodeId);
				break;
			}

			case EExecCaptureEvent::NodeExeEnd:
				if (!OpenWindows.IsEmpty())
				{
					OpenWindows.Pop(EAllowShrinking::No);
				}
				break;

			default:
				// Non-structural events go to the innermost open node execution window's batch.
				// Looked up by id at use: FindOrAdd above can rehash the map, so pointers must
				// not be cached across windows.
				if (!OpenWindows.IsEmpty() && !CurrentLinkIds.Contains(OpenWindows.Last()))
				{
					NodeEventBatches.FindChecked(OpenWindows.Last()).Last().Events.Add(Ev);
				}
				break;
		}
	}
}

// Drains the next batch of events captured inside the node's execution window, so
// registrations/signals/unregisters made by the original node replay from the same
// bIsExecuting context and flow into PendingOperations naturally.
void FExecutionCapturePlayer::DrainNodeBatch(uint32 CapturedId)
{
	// The graph-setup Execute in Replay() does not correspond to any captured frame.
	if (bGraphSetupPass || !ReplayManager)
	{
		return;
	}

	TArray<FNodeBatch>* Batches = NodeEventBatches.Find(CapturedId);
	if (!Batches)
	{
		return;
	}
	int32& Idx = NodeBatchIndices.FindOrAdd(CapturedId, 0);

	// Seq-aligned consumption: a batch is drained at the ExecSeq it was captured at, so a single
	// missed run does not leave the node permanently offset (consuming every later batch one
	// window late and smearing its events across time). Catch up over windows the replay missed:
	// empty ones drop silently (counted), event-bearing ones drain late (content preserved).
	while (Batches->IsValidIndex(Idx) && (*Batches)[Idx].ExecSeq < ExecSequenceNumber)
	{
		const FNodeBatch& Missed = (*Batches)[Idx++];
		if (Missed.Events.Num())
		{
			uint32& LateCount = LateDrainedBatchesPerNode.FindOrAdd(CapturedId);
			if (LateCount++ == 0)
			{
				UE_LOGF(LogExecutionManager, Warning,
					"ExecutionCapture replay: %ls draining missed window late (captured ExecSeq %u, now %u, %d event(s)); totals in the report",
					*DescribeNode(CapturedId), Missed.ExecSeq, ExecSequenceNumber, Missed.Events.Num());
			}
			for (const FEventRecord& Ev : Missed.Events)
			{
				ReplayOneEvent(*ReplayManager, Ev);
			}
		}
		else
		{
			SkippedEmptyWindowsPerNode.FindOrAdd(CapturedId)++;
		}
	}

	if (!Batches->IsValidIndex(Idx) || (*Batches)[Idx].ExecSeq > ExecSequenceNumber)
	{
		// The replay ran this node at a seq with no captured window: consume nothing; the
		// matching batch (if any) waits for its own seq.
		ExtraRunsPerNode.FindOrAdd(CapturedId)++;
		return;
	}

	const FNodeBatch& Batch = (*Batches)[Idx++];
	for (const FEventRecord& Ev : Batch.Events)
	{
		ReplayOneEvent(*ReplayManager, Ev);
	}
}

TExecuteFn FExecutionCapturePlayer::MakeNodeExeFn(uint32 CapturedId)
{
	return [this, CapturedId](float DT)
	{
		DrainNodeBatch(CapturedId);
	};
}

UExecCaptureReplayProxy* FExecutionCapturePlayer::MakeReplayProxy(uint32 CapturedId)
{
	UExecCaptureReplayProxy* Proxy = NewObject<UExecCaptureReplayProxy>();
	Proxy->Player = this;
	Proxy->CapturedNodeId = CapturedId;
	ReplayProxies.Emplace(Proxy);
	return Proxy;
}

// A ConnectorMap entry can be a stale connector of another node type when the captured session
// reused the id (see AddConnectorMapping); RegisterGraphLink hard-asserts on non stand-alone
// targets, so divergent links are skipped instead of registered.
bool FExecutionCapturePlayer::IsStandAloneContinuation(const FUpdateConnector* Connector)
{
	return Connector && Connector->UpdateNode && Connector->UpdateNode->Type == FUpdateNodeBase::Continuation &&
		static_cast<const FContinuationNode*>(Connector->UpdateNode)->bStandAlone;
}

void FExecutionCapturePlayer::ReplaySnapshot(FExecutionManager& Manager)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionCapturePlayer::ReplaySnapshot);
	// Map the captured Root ID to the fresh manager's own Root so that nodes whose only
	// dep was the auto-root connection resolve to the correct anchor node rather than a
	// duplicate registered from the snapshot.
	if (CapturedRootNodeId != static_cast<uint32>(INDEX_NONE) && Manager.Root.IsConnected())
	{
		ConnectorMap.Add(CapturedRootNodeId, Manager.Root);
	}

	// Ascending NodeId approximates registration order, but a recycled index can give a dependency
	// a higher id than its dependent. Dropped RunAfter/RunBefore/Signaling ids are restored when
	// the other endpoint registers its side of the edge (edges are stored on both nodes).
	// SignaledBy instead gates registration (worklist below): a Signaling-bearing node registered
	// with its SignaledBy dropped trips the manager's signal-source checkf. Graph links defer
	// until their target continuation exists.
	Nodes.Sort([](const FNodeRecord& A, const FNodeRecord& B) { return A.NodeId < B.NodeId; });

	TArray<const FNodeRecord*> Pending;
	Pending.Reserve(Nodes.Num());
	for (const FNodeRecord& Rec : Nodes)
	{
		Pending.Add(&Rec);
	}

	// Mutual signal gating (one registration resolves SignaledBy+Signaling onto both endpoints)
	// never becomes ready by ordering alone. A stalled pass registers the remaining non-link
	// records with their unresolved sources dropped: the other endpoint's registration restores
	// the edge, and the drop lands in the divergence report.
	bool bProgressed = true;
	bool bDropUnresolvedSignaledBy = false;
	while (!Pending.IsEmpty())
	{
		if (!bProgressed)
		{
			if (bDropUnresolvedSignaledBy)
			{
				break;	// only links with genuinely unresolvable targets remain
			}
			bDropUnresolvedSignaledBy = true;
		}
		bProgressed = false;
		for (int32 PendingIdx = 0; PendingIdx < Pending.Num(); )
		{
			const FNodeRecord& Rec = *Pending[PendingIdx];
			const FUpdateNodeBase::NodeType RecType = static_cast<FUpdateNodeBase::NodeType>(Rec.NodeType);

			bool bReady = true;
			if (RecType == FUpdateNodeBase::GraphLink)
			{
				bReady = IsStandAloneContinuation(ConnectorMap.Find(Rec.LinkedNodeId));
			}
			else
			{
				for (uint32 SourceId : Rec.Deps.SignaledBy)
				{
					if (!ConnectorMap.Contains(SourceId))
					{
						bReady = bDropUnresolvedSignaledBy;
						if (bReady)
						{
							LogUnresolvedEvent(TEXT("RegisterNode (snapshot, deferred signal source)"), SourceId);
						}
						break;
					}
				}
			}

			if (!bReady)
			{
				++PendingIdx;
				continue;
			}

			FUpdateDependencies Deps = BuildDeps(Rec.Deps);

			FUpdateConnector Connector;
			const uint32 CapturedId = Rec.NodeId;

			switch (RecType)
			{
				case FUpdateNodeBase::Sync:
					Connector = Manager.RegisterSyncNode(Rec.Name, Rec.bSignalable, Deps);
					break;

				case FUpdateNodeBase::Function:
					Connector = Manager.RegisterFunction(Rec.Name, MakeNodeExeFn(CapturedId), Deps, Rec.Interval);
					break;

				case FUpdateNodeBase::Object:
				{
					// The captured object cannot exist during replay, but the node must still invoke
					// an update so the events captured inside its execution windows drain; object
					// update callbacks register/signal/unregister too.
					Connector = Manager.RegisterObjectFunction(MakeReplayProxy(CapturedId),
						(TUObjectExecuteFn)&UExecCaptureReplayProxy::ReplayUpdate, Deps, Rec.Interval, Rec.MaxThreadWidth);
					break;
				}

				case FUpdateNodeBase::Continuation:
					Connector = Manager.RegisterContinuation(Rec.Name, Deps, Rec.bStandAlone);
					break;

				case FUpdateNodeBase::GraphLink:
					Connector = Manager.RegisterGraphLink(Rec.Name, *ConnectorMap.Find(Rec.LinkedNodeId), Deps);
					break;

				default:
					ensureMsgf(false, TEXT("ExecutionCapture: unknown node type %u"), Rec.NodeType);
					break;
			}

			if (Connector.IsConnected())
			{
				ConnectorMap.Add(CapturedId, MoveTemp(Connector));
			}
			Pending.RemoveAt(PendingIdx);
			bProgressed = true;
		}
	}

	// Only graph links whose target never resolved can remain: skipping beats registering a link
	// against the wrong node.
	for (const FNodeRecord* Rec : Pending)
	{
		LogUnresolvedEvent(TEXT("RegisterGraphLink (snapshot)"), Rec->NodeId);
	}
}

FString FExecutionCapturePlayer::DescribeNode(uint32 NodeId) const
{
	if (const FString* Desc = NodeDescriptions.Find(NodeId))
	{
		return FString::Printf(TEXT("node %u (%s)"), NodeId, **Desc);
	}
	return FString::Printf(TEXT("node %u"), NodeId);
}

void FExecutionCapturePlayer::BuildNodeDescriptions()
{
	NodeDescriptions.Reset();

	auto TypeName = [](uint8 NodeType) -> const TCHAR*
	{
		switch (static_cast<FUpdateNodeBase::NodeType>(NodeType))
		{
			case FUpdateNodeBase::Sync:				return TEXT("Sync");
			case FUpdateNodeBase::Function:			return TEXT("Function");
			case FUpdateNodeBase::Object:			return TEXT("Object");
			case FUpdateNodeBase::Continuation:		return TEXT("Continuation");
			case FUpdateNodeBase::GraphLink:		return TEXT("GraphLink");
			default:								return TEXT("Unknown");
		}
	};

	auto MakeDesc = [](const TCHAR* Type, const FName& Name) -> FString
	{
		return Name.IsNone() ? FString(Type) : FString::Printf(TEXT("%s '%s'"), Type, *Name.ToString());
	};

	for (const FNodeRecord& Rec : Nodes)
	{
		NodeDescriptions.Add(Rec.NodeId, MakeDesc(TypeName(Rec.NodeType), Rec.Name));
	}

	for (const FEventRecord& Ev : Events)
	{
		switch (Ev.Type)
		{
			case EExecCaptureEvent::RegisterSyncNode:		NodeDescriptions.Add(Ev.OutNodeId, MakeDesc(TEXT("Sync"), Ev.Name)); break;
			case EExecCaptureEvent::RegisterFunction:		NodeDescriptions.Add(Ev.OutNodeId, MakeDesc(TEXT("Function"), Ev.Name)); break;
			case EExecCaptureEvent::RegisterObjectFunction:	NodeDescriptions.Add(Ev.OutNodeId, MakeDesc(TEXT("Object"), Ev.Name)); break;
			case EExecCaptureEvent::RegisterContinuation:	NodeDescriptions.Add(Ev.OutNodeId, MakeDesc(TEXT("Continuation"), Ev.Name)); break;
			case EExecCaptureEvent::RegisterGraphLink:		NodeDescriptions.Add(Ev.OutNodeId, MakeDesc(TEXT("GraphLink"), Ev.Name)); break;
			default: break;
		}
	}
}

void FExecutionCapturePlayer::LogUnresolvedEvent(const TCHAR* EventName, uint32 NodeId)
{
	++NumUnresolvedEvents;
	if (NumUnresolvedEvents <= MaxDivergenceLogLines)
	{
		UE_LOGF(LogExecutionManager, Warning,
			"ExecutionCapture replay: %ls event dropped: %ls not in connector map (registration lost to divergence, or node already released)",
			EventName, *DescribeNode(NodeId));
	}
}

void FExecutionCapturePlayer::LogDivergenceReport() const
{
	uint32 NodesWithLostEvents   = 0;
	uint32 TotalLostWindows      = 0;
	uint32 TotalLostEvents       = 0;
	uint32 DetailLines           = 0;

	for (const TPair<uint32, TArray<FNodeBatch>>& Pair : NodeEventBatches)
	{
		const int32 Consumed = NodeBatchIndices.FindRef(Pair.Key);	// 0 when the node never executed

		// Only leftover windows that carry events matter: windows are recorded for every node
		// type the captured graph ran, but only function and object nodes consume them in
		// replay (object nodes via UExecCaptureReplayProxy); sync/continuation windows carry
		// no events, so empty leftovers are expected and benign.
		int32  LostWindows     = 0;
		int32  LostEvents      = 0;
		uint32 FirstLostSeq    = 0;
		for (int32 i = Consumed; i < Pair.Value.Num(); ++i)
		{
			if (Pair.Value[i].Events.Num())
			{
				if (LostWindows == 0)
				{
					FirstLostSeq = Pair.Value[i].ExecSeq;
				}
				++LostWindows;
				LostEvents += Pair.Value[i].Events.Num();
			}
		}

		if (LostWindows > 0)
		{
			++NodesWithLostEvents;
			TotalLostWindows += LostWindows;
			TotalLostEvents  += LostEvents;
			if (++DetailLines <= MaxDivergenceLogLines)
			{
				UE_LOGF(LogExecutionManager, Warning,
					"ExecutionCapture replay: %ls lost %d event(s) across %d unconsumed window(s), first at ExecSeq %u (consumed %d/%d windows)",
					*DescribeNode(Pair.Key), LostEvents, LostWindows, FirstLostSeq, Consumed, Pair.Value.Num());
			}
		}
	}

	// Per-node seq-alignment accounting. Skipped empty windows are runs the replay missed with
	// nothing in them (harmless in themselves, but they locate WHERE a node's gating diverged);
	// late drains preserved content but fired after their captured seq; extra runs are replay
	// executions with no captured window at that seq (lead drift).
	auto LogCountMap = [this](const TMap<uint32, uint32>& Map, const TCHAR* What, uint32& OutTotal)
	{
		uint32 Lines = 0;
		for (const TPair<uint32, uint32>& Pair : Map)
		{
			OutTotal += Pair.Value;
			if (++Lines <= MaxDivergenceLogLines)
			{
				UE_LOGF(LogExecutionManager, Warning,
					"ExecutionCapture replay: %ls %ls x%u",
					*DescribeNode(Pair.Key), What, Pair.Value);
			}
		}
	};

	uint32 TotalSkipped = 0;
	uint32 TotalLate    = 0;
	uint32 TotalExtra   = 0;
	LogCountMap(SkippedEmptyWindowsPerNode, TEXT("skipped empty missed window(s)"), TotalSkipped);
	LogCountMap(LateDrainedBatchesPerNode,  TEXT("late-drained window(s)"),         TotalLate);
	LogCountMap(ExtraRunsPerNode,           TEXT("extra run(s) with no captured window"), TotalExtra);

	if (NodesWithLostEvents || NumUnresolvedEvents || TotalSkipped || TotalLate || TotalExtra)
	{
		UE_LOGF(LogExecutionManager, Warning,
			"ExecutionCapture replay: DIVERGENCE SUMMARY: %u node(s) lost %u event(s) across %u unconsumed window(s); %u unresolved event(s) dropped; %u empty missed window(s) skipped (%d node(s)); %u late-drained window(s) (%d node(s)); %u extra run(s) (%d node(s))",
			NodesWithLostEvents, TotalLostEvents, TotalLostWindows, NumUnresolvedEvents,
			TotalSkipped, SkippedEmptyWindowsPerNode.Num(),
			TotalLate, LateDrainedBatchesPerNode.Num(),
			TotalExtra, ExtraRunsPerNode.Num());
	}
	else
	{
		UE_LOGF(LogExecutionManager, Log,
			"ExecutionCapture replay: no divergence detected (all windows consumed at their captured seq, all events resolved)");
	}
}

void FExecutionCapturePlayer::AddConnectorMapping(FExecutionManager& Manager, uint32 CapturedId, FUpdateConnector&& Conn)
{
	if (CapturedId == static_cast<uint32>(INDEX_NONE))
	{
		return;
	}

	if (FUpdateConnector* Existing = ConnectorMap.Find(CapturedId))
	{
		// The captured session released this NodeId before reusing it; if our entry is still
		// live, the replay diverged (an execution window holding the Unregister was never
		// consumed, typically a node that executed fewer times than in the capture). Release
		// the stale node so the slot tracks the capture as closely as possible; replacing a live
		// connector in the map would trip its still-connected destructor ensure.
		UE_LOGF(LogExecutionManager, Warning,
			"ExecutionCapture replay: %ls reused while still live; replay diverged (unconsumed Unregister); releasing stale node", *DescribeNode(CapturedId));
		if (Existing->IsConnected())
		{
			Manager.Unregister(*Existing);
		}
		ConnectorMap.Remove(CapturedId);
	}

	ConnectorMap.Add(CapturedId, MoveTemp(Conn));
}

void FExecutionCapturePlayer::ReplayOneEvent(FExecutionManager& Manager, const FEventRecord& Event)
{
	switch (Event.Type)
	{
		case EExecCaptureEvent::RegisterSyncNode:
		{
			FUpdateDependencies Deps = BuildDeps(Event.Deps);
			FUpdateConnector Conn = Manager.RegisterSyncNode(Event.Name, Event.bSignalable, Deps);
			AddConnectorMapping(Manager, Event.OutNodeId, MoveTemp(Conn));
			break;
		}
		case EExecCaptureEvent::RegisterFunction:
		{
			FUpdateDependencies Deps = BuildDeps(Event.Deps);
			// Stream-registered nodes can have captured node-exe windows too (they lived through
			// later frames of the capture); install the batch-draining lambda so nested
			// registrations/signals made during their execution replay faithfully.
			FUpdateConnector Conn = Manager.RegisterFunction(Event.Name, MakeNodeExeFn(Event.OutNodeId), Deps, Event.Interval);
			AddConnectorMapping(Manager, Event.OutNodeId, MoveTemp(Conn));
			break;
		}
		case EExecCaptureEvent::RegisterObjectFunction:
		{
			FUpdateDependencies Deps = BuildDeps(Event.Deps);
			FUpdateConnector Conn = Manager.RegisterObjectFunction(MakeReplayProxy(Event.OutNodeId),
				(TUObjectExecuteFn)&UExecCaptureReplayProxy::ReplayUpdate, Deps, Event.Interval, Event.MaxThreadWidth);
			AddConnectorMapping(Manager, Event.OutNodeId, MoveTemp(Conn));
			break;
		}
		case EExecCaptureEvent::RegisterContinuation:
		{
			FUpdateDependencies Deps = BuildDeps(Event.Deps);
			FUpdateConnector Conn = Manager.RegisterContinuation(Event.Name, Deps, Event.bStandAlone);
			AddConnectorMapping(Manager, Event.OutNodeId, MoveTemp(Conn));
			break;
		}
		case EExecCaptureEvent::RegisterGraphLink:
		{
			FUpdateConnector* LinkedC = ConnectorMap.Find(Event.OtherNodeId);
			if (!IsStandAloneContinuation(LinkedC))
			{
				LogUnresolvedEvent(TEXT("RegisterGraphLink"), Event.OtherNodeId);
				break;
			}
			FUpdateDependencies Deps = BuildDeps(Event.Deps);
			FUpdateConnector Conn = Manager.RegisterGraphLink(Event.Name, *LinkedC, Deps);
			AddConnectorMapping(Manager, Event.OutNodeId, MoveTemp(Conn));
			break;
		}
		case EExecCaptureEvent::Unregister:
			if (FUpdateConnector* C = ConnectorMap.Find(Event.NodeId))
			{
				Manager.Unregister(*C);
				ConnectorMap.Remove(Event.NodeId);
			}
			else
			{
				LogUnresolvedEvent(TEXT("Unregister"), Event.NodeId);
			}
			break;
		case EExecCaptureEvent::RunAfter:
		{
			FUpdateConnector* NodeC  = ConnectorMap.Find(Event.NodeId);
			FUpdateConnector* AfterC = ConnectorMap.Find(Event.OtherNodeId);
			if (NodeC && AfterC)
			{
				Manager.RunAfter(*NodeC, *AfterC);
			}
			else
			{
				LogUnresolvedEvent(TEXT("RunAfter"), !NodeC ? Event.NodeId : Event.OtherNodeId);
			}
			break;
		}
		case EExecCaptureEvent::RunBefore:
		{
			FUpdateConnector* NodeC   = ConnectorMap.Find(Event.NodeId);
			FUpdateConnector* BeforeC = ConnectorMap.Find(Event.OtherNodeId);
			if (NodeC && BeforeC)
			{
				Manager.RunBefore(*NodeC, *BeforeC);
			}
			else
			{
				LogUnresolvedEvent(TEXT("RunBefore"), !NodeC ? Event.NodeId : Event.OtherNodeId);
			}
			break;
		}
		case EExecCaptureEvent::Signal:
			if (FUpdateConnector* C = ConnectorMap.Find(Event.NodeId))
			{
				Manager.Signal(*C);
			}
			else
			{
				LogUnresolvedEvent(TEXT("Signal"), Event.NodeId);
			}
			break;
		default:
			// ExecuteStart/End, ContinueStart/End, NodeExeStart/End handled in ReplayEvents
			break;
	}
}

void FExecutionCapturePlayer::ReplayEvents(FExecutionManager& Manager)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionCapturePlayer::ReplayEvents);
	ExecSequenceNumber = 0;
	// Depth, not a bool: graph-link windows nest the linked graph's node windows inside them
	int32 NodeExeDepth = 0;

	for (const FEventRecord& Ev : Events)
	{
		switch (Ev.Type)
		{
			case EExecCaptureEvent::ExecuteStart:
			{
				++ExecSequenceNumber;
				ensureMsgf(Ev.ExecSeq == ExecSequenceNumber,
					TEXT("ExecutionCapture replay: ExecuteStart ExecSeq mismatch (got %u, expected %u)"),
					Ev.ExecSeq, ExecSequenceNumber);
				Manager.Execute(Ev.DT);
				break;
			}
			case EExecCaptureEvent::ContinueStart:
			{
				// The seq advances even when the Continue cannot be re-issued: window batches
				// align to the captured seq
				++ExecSequenceNumber;
				ensureMsgf(Ev.ExecSeq == ExecSequenceNumber,
					TEXT("ExecutionCapture replay: ContinueStart ExecSeq mismatch (got %u, expected %u)"),
					Ev.ExecSeq, ExecSequenceNumber);
				if (NodeExeDepth > 0)
				{
					// Issued from inside a node's execution window in the captured session; it
					// cannot be re-issued from top level, surface it as a divergence
					LogUnresolvedEvent(TEXT("Continue (nested in a node window)"), Ev.NodeId);
					break;
				}
				if (FUpdateConnector* C = ConnectorMap.Find(Ev.NodeId))
				{
					Manager.Continue(*C, Ev.DT);
				}
				else
				{
					// A skipped Continue drops every node execution of that resume, major
					// divergence source, always worth surfacing.
					LogUnresolvedEvent(TEXT("Continue"), Ev.NodeId);
				}
				break;
			}
			case EExecCaptureEvent::ExecuteEnd:
			case EExecCaptureEvent::ContinueEnd:
				break;
			// Events inside a function/object NodeExe window are handled by the draining
			// lambdas set up in ReplaySnapshot (sync/continuation windows carry no events, and
			// graph-link windows only carry machine-generated events that replay regenerates).
			// Processing them again here would duplicate node registrations and corrupt graph state.
			case EExecCaptureEvent::NodeExeStart:
				++NodeExeDepth;
				break;
			case EExecCaptureEvent::NodeExeEnd:
				NodeExeDepth = FMath::Max(NodeExeDepth - 1, 0);
				break;
			default:
				if (NodeExeDepth == 0)
				{
					ReplayOneEvent(Manager, Ev);
				}
				break;
		}
	}
}

void FExecutionCapturePlayer::Replay(UExecutionSubsystem& Subsystem)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionCapturePlayer::Replay);
	ConnectorMap.Reset();
	NodeEventBatches.Reset();
	NodeBatchIndices.Reset();
	ReplayProxies.Reset();
	SkippedEmptyWindowsPerNode.Reset();
	LateDrainedBatchesPerNode.Reset();
	ExtraRunsPerNode.Reset();
	NumUnresolvedEvents = 0;

	BuildNodeDescriptions();

	ReplayManager = MakeUnique<FExecutionManager>();
	Subsystem.Override(*ReplayManager);

	PreprocessEventBatches();

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionCapturePlayer::Replay::Snapshot);
		ReplaySnapshot(*ReplayManager);
	}

	// Settle the snapshot into built graphs before replaying the event stream: the snapshot
	// registrations are all pending inserts until an Execute drains them, and the captured
	// session's first frame ran against fully-built graphs, so replay must too. Node lambdas
	// skip batch consumption during this pass (bGraphSetupPass); continuations that suspend are
	// discarded by the next Execute as usual.
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionCapturePlayer::Replay::GraphSetup);
		TGuardValue<bool> SetupGuard(bGraphSetupPass, true);
		ReplayManager->Execute(0.0f);
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FExecutionCapturePlayer::Replay::Events);
		ReplayEvents(*ReplayManager);
	}

	LogDivergenceReport();

	// Links first: unregistering an anchor while a scheduled link still holds it trips the
	// manager's teardown-order ensure
	for (auto& Pair : ConnectorMap)
	{
		FUpdateConnector& Connector = Pair.Value;
		if (Connector.IsConnected() && Connector.UpdateNode != ReplayManager->Root.UpdateNode &&
			Connector.UpdateNode->Type == FUpdateNodeBase::GraphLink)
		{
			ReplayManager->Unregister(Connector);
		}
	}
	for (auto& Pair : ConnectorMap)
	{
		FUpdateConnector& Connector = Pair.Value;
		// The map holds a copy of the replay manager's own Root handle (see ReplaySnapshot);
		// Root is unregistered by ~FExecutionManager, so only release our copy.
		if (Connector.UpdateNode == ReplayManager->Root.UpdateNode)
		{
			Connector.Reset();
		}
		else if (Connector.IsConnected())
		{
			ReplayManager->Unregister(Connector);
		}
	}

	// return to the system manager
	Subsystem.Reset();

	// All object nodes are unregistered above; the stand-in objects can go.
	for (TStrongObjectPtr<UExecCaptureReplayProxy>& Proxy : ReplayProxies)
	{
		if (Proxy.IsValid())
		{
			Proxy->Player = nullptr;
		}
	}
	ReplayProxies.Reset();
}

//----------------------------------------------------------------------//
// Console commands
//----------------------------------------------------------------------//

namespace
{
	static TUniquePtr<FExecutionCaptureRecorder> GActiveRecorder;

	static FAutoConsoleCommand CmdStartCapture(
		TEXT("EntityFramework.Execution.StartCapture"),
		TEXT("Start capturing FExecutionManager API calls. Usage: StartCapture <filename>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() < 1)
			{
				UE_LOGF(LogExecutionManager, Warning, "ExecutionCapture: usage: StartCapture <filename>");
				return;
			}
			FExecutionManager* Manager = FExecutionManager::TryGet();
			if (!Manager)
			{
				UE_LOGF(LogExecutionManager, Warning, "ExecutionCapture: no active FExecutionManager");
				return;
			}
			if (GActiveRecorder && GActiveRecorder->IsActive())
			{
				UE_LOGF(LogExecutionManager, Warning, "ExecutionCapture: already capturing");
				return;
			}
			GActiveRecorder = MakeUnique<FExecutionCaptureRecorder>();
			GActiveRecorder->StartCapture(*Manager, Args[0]);
			UE_LOGF(LogExecutionManager, Log, "ExecutionCapture: started capture to '%ls'", *Args[0]);
		}));

	static FAutoConsoleCommand CmdStopCapture(
		TEXT("EntityFramework.Execution.StopCapture"),
		TEXT("Stop the active FExecutionManager capture."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			if (GActiveRecorder)
			{
				GActiveRecorder->StopCapture();
				GActiveRecorder.Reset();
			}
			UE_LOGF(LogExecutionManager, Log, "ExecutionCapture: capture stopped");
		}));

	static FAutoConsoleCommand CmdReplay(
		TEXT("EntityFramework.Execution.Replay"),
		TEXT("Replay a capture file against the live ExecutionSubsystem. Usage: Replay <filename>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() < 1)
			{
				UE_LOGF(LogExecutionManager, Warning, "ExecutionCapture: usage: Replay <filename>");
				return;
			}
			UExecutionSubsystem* Subsystem = UExecutionSubsystem::Get();
			if (!Subsystem)
			{
				UE_LOGF(LogExecutionManager, Warning, "ExecutionCapture: no active UExecutionSubsystem");
				return;
			}
			FExecutionCapturePlayer Player;
			if (!Player.Load(Args[0]))
			{
				return;
			}
			UE_LOGF(LogExecutionManager, Log, "ExecutionCapture: replaying '%ls'", *Args[0]);
			Player.Replay(*Subsystem);
			UE_LOGF(LogExecutionManager, Log, "ExecutionCapture: replay complete");
		}));
}

#endif // UE_ENABLE_EXECUTIONMANAGER_CAPTURE
