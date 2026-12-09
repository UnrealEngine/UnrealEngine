// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ExecutionManager.h"
#include "UObject/StrongObjectPtr.h"

class FArchive;
class UExecutionSubsystem;

#if UE_ENABLE_EXECUTIONMANAGER_CAPTURE

// Wire-format event type tag, shared by recorder and player.
enum class EExecCaptureEvent : uint8
{
	RegisterSyncNode       = 0,
	RegisterFunction       = 1,
	RegisterObjectFunction = 2,
	RegisterContinuation   = 3,
	Unregister             = 4,
	RunAfter               = 5,
	RunBefore              = 6,
	Signal                 = 7,
	ExecuteStart           = 8,
	ExecuteEnd             = 9,
	ContinueStart          = 10,
	ContinueEnd            = 11,
	NodeExeStart           = 12,
	NodeExeEnd             = 13,
	RegisterGraphLink      = 14,
};

// Attached to FExecutionManager::CaptureRecorder. Writes a snapshot of
// the current graph state followed by a stream of API-call events.
class FExecutionCaptureRecorder
{
public:
	FExecutionCaptureRecorder() = default;
	FExecutionCaptureRecorder(const FExecutionCaptureRecorder&) = delete;
	FExecutionCaptureRecorder& operator=(const FExecutionCaptureRecorder&) = delete;
	~FExecutionCaptureRecorder();
	void StartCapture(FExecutionManager& Manager, const FString& FilePath);
	void StopCapture();
	// Called by FExecutionManager::~FExecutionManager so the destructor does not
	// dereference a manager that is already being torn down.
	void DetachFromManager();
	bool IsActive() const
	{
		return Archive != nullptr;
	}

	void OnRegisterSyncNode(FName Name, bool bSignalable, const FUpdateDependencies& Deps, const FUpdateConnector& Connector);
	void OnRegisterFunction(FName Name, const FUpdateDependencies& Deps, float Interval, const FUpdateConnector& Connector);
	void OnRegisterObjectFunction(FName Name, const FUpdateDependencies& Deps, float Interval, uint8 MaxThreadWidth, const FUpdateConnector& Connector);
	void OnRegisterContinuation(FName Name, bool bStandAlone, const FUpdateDependencies& Deps, const FUpdateConnector& Connector);
	void OnRegisterGraphLink(FName Name, const FUpdateConnector& LinkedContinuation, const FUpdateDependencies& Deps, const FUpdateConnector& Connector);
	void OnUnregister(const FUpdateConnector& Connector);
	void OnRunAfter(const FUpdateConnector& Node, const FUpdateConnector& After);
	void OnRunBefore(const FUpdateConnector& Node, const FUpdateConnector& Before);
	void OnSignal(const FUpdateConnector& Connector);
	void OnExecuteStart(float DT);
	void OnExecuteEnd();
	void OnContinueStart(const FUpdateConnector& FromConnector, float DT);
	void OnContinueEnd();
	void OnNodeExeStart(uint32 NodeId);
	void OnNodeExeEnd(uint32 NodeId);

private:
	void WriteSnapshot(const FExecutionManager& Manager);

	// These need friend access to FUpdateConnector::UpdateNode, which is granted
	// via "friend class FExecutionCaptureRecorder" in UpdateConnector.h.
	static uint32 NodeIdOf(const FUpdateConnector& C);
	static void   SerializeDepIds(FArchive& Ar, const FUpdateDependencies& Deps,
	                               TArray<uint32>& OutRunAfter, TArray<uint32>& OutRunBefore, TArray<uint32>& OutSignaling, TArray<uint32>& OutSignaledBy);
	static void   WriteDeps(FArchive& Ar, const FUpdateDependencies& Deps);
	static void   WriteEventType(FArchive& Ar, EExecCaptureEvent Type);

	FExecutionManager* OwningManager = nullptr;
	FArchive* Archive = nullptr;

	uint32 ExecSequenceNumber = 0;

	// Depth trackers for capture suppression: Signal/Unregister/RunAfter calls made inside our
	// manager's Execute/Continue but outside any node execution window are machine re-invocations
	// of deferred operations (step-2 re-delivery of deferred signals, drained Unregister/RunAfter
	// lambdas). The player's manager regenerates those internally during replay, so capturing
	// them would double-apply; e.g. a re-signal replayed after Execute returns persists into
	// the next frame and runs graphs that never ran in the captured session.
	int32 ExecutionDepth = 0;
	int32 NodeWindowDepth = 0;

	bool IsMachineReinvocation() const
	{
		return ExecutionDepth > 0 && NodeWindowDepth == 0;
	}
};

class UExecCaptureReplayProxy;

// Loads a capture file and replays it against a fresh FExecutionManager
// injected via UExecutionSubsystem::Override. Function nodes receive an
// execute lambda that drains the events originally captured inside that
// node's execution window, so deferred Register/Unregister/Signal calls
// flow naturally into PendingOperations because bIsExecuting == true.
// Object-update nodes get a UExecCaptureReplayProxy instance so their windows
// drain from a real object update. Sync and continuation nodes have no
// callbacks and run no user code, so their captured windows carry no events;
// the divergence report ignores event-less leftover windows. Graph links are
// re-registered against their captured target and also run no user code, but
// their windows are not empty: they nest the linked graph's node windows, and
// events directly inside them are machine generated, so the player drops them
// (the replayed link run regenerates them).
class FExecutionCapturePlayer
{
public:
	bool Load(const FString& FilePath);
	void Replay(UExecutionSubsystem& Subsystem);

	// Seq-aligned consumption of the given node's captured execution-window batches: catches up
	// through missed earlier windows, and consumes nothing when the next batch is still ahead of
	// the replay sequence (or during the graph-setup pass). Called by the function-node lambdas
	// and by UExecCaptureReplayProxy::ReplayUpdate.
	void DrainNodeBatch(uint32 CapturedId);

private:
	// Serialized dependency node-ID sets (corresponds to FUpdateDependencies)
	struct FSerializedDeps
	{
		TArray<uint32> RunAfter;
		TArray<uint32> RunBefore;
		TArray<uint32> Signaling;
		TArray<uint32> SignaledBy;
	};

	// Snapshot record for one node
	struct FNodeRecord
	{
		uint32           NodeId         = 0;
		uint8            NodeType       = 0;	// FUpdateNodeBase::NodeType
		FName            Name;
		FSerializedDeps  Deps;
		bool             bSignalable    = false;
		bool             bIsSignalable  = false;
		bool             bStandAlone    = false;	// continuations only
		uint32           LinkedNodeId   = static_cast<uint32>(INDEX_NONE);	// graph links only
		float            Interval       = 0.0f;
		uint8            MaxThreadWidth = 1;
	};

	// Flat event record; unused fields per event type are left default
	struct FEventRecord
	{
		EExecCaptureEvent Type           = EExecCaptureEvent::ExecuteEnd;
		// Register payloads
		FName             Name;
		FSerializedDeps   Deps;
		float             Interval       = 0.0f;
		uint8             MaxThreadWidth = 1;
		bool              bSignalable    = false;
		bool              bStandAlone    = false;	// RegisterContinuation
		uint32            OutNodeId      = 0;
		// Single-node events (Unregister, Signal, RunAfter/Before, NodeExeStart/End)
		uint32            NodeId         = 0;
		uint32            OtherNodeId    = 0;	// second node for RunAfter/RunBefore, linked continuation for RegisterGraphLink
		// Execute / Continue
		float             DT             = 0.0f;
		// Sequence validation
		uint32            ExecSeq        = 0;
	};

	// One execution window for a node: the events captured between NodeExeStart/End
	struct FNodeBatch
	{
		uint32               ExecSeq = 0;
		TArray<FEventRecord> Events;
	};

	TArray<FNodeRecord>              Nodes;
	TArray<FEventRecord>             Events;

	TMap<uint32, FUpdateConnector>   ConnectorMap;		// captured NodeId -> live connector
	TMap<uint32, TArray<FNodeBatch>> NodeEventBatches;	// NodeId -> ordered batches
	TMap<uint32, int32>              NodeBatchIndices;	// NodeId -> next-to-consume index

	uint32 CapturedRootNodeId    = static_cast<uint32>(INDEX_NONE);
	uint32 ExecSequenceNumber    = 0;

	TUniquePtr<FExecutionManager> ReplayManager;

	// Stand-in objects for replayed object-update nodes; kept alive for the replay's duration.
	TArray<TStrongObjectPtr<UExecCaptureReplayProxy>> ReplayProxies;

	// True during the graph-setup Execute in Replay(): that pass only drains the snapshot
	// registrations into built graphs and does not correspond to any captured frame, so node
	// lambdas must not consume their captured event batches during it.
	bool bGraphSetupPass = false;

	void PreprocessEventBatches();
	void ReplaySnapshot(FExecutionManager& Manager);
	void ReplayEvents(FExecutionManager& Manager);
	void ReplayOneEvent(FExecutionManager& Manager, const FEventRecord& Event);
	FUpdateDependencies BuildDeps(const FSerializedDeps& Deps) const;
	TExecuteFn MakeNodeExeFn(uint32 CapturedId);
	UExecCaptureReplayProxy* MakeReplayProxy(uint32 CapturedId);
	void AddConnectorMapping(FExecutionManager& Manager, uint32 CapturedId, FUpdateConnector&& Conn);
	void LogUnresolvedEvent(const TCHAR* EventName, uint32 NodeId);
	void LogDivergenceReport() const;
	void BuildNodeDescriptions();
	FString DescribeNode(uint32 NodeId) const;

	// Divergence diagnostics, reset per Replay(). Individual warnings are capped; the
	// end-of-replay report always carries the full totals.
	// Batch consumption is seq-aligned (see DrainNodeBatch): per node we track windows the
	// replay missed (skipped when empty, drained late when event-bearing) and runs the replay
	// performed that have no captured window at that seq.
	static constexpr uint32 MaxDivergenceLogLines = 100;
	uint32 NumUnresolvedEvents = 0;
	TMap<uint32, uint32> SkippedEmptyWindowsPerNode;
	TMap<uint32, uint32> LateDrainedBatchesPerNode;
	TMap<uint32, uint32> ExtraRunsPerNode;

	// Captured NodeId -> "<Type> '<Name>'" for diagnostics; on id reuse the latest registration
	// wins, matching the id's final holder.
	TMap<uint32, FString> NodeDescriptions;

	// These access private nested types (FSerializedDeps, FEventRecord) and so must be
	// class members.
	static void ReadDeps(FArchive& Ar, FSerializedDeps& Out);
	static void ReadEventRecord(FArchive& Ar, FEventRecord& Event);

	// Needs friend access to FUpdateConnector::UpdateNode.
	static bool IsStandAloneContinuation(const FUpdateConnector* Connector);
};

#endif // UE_ENABLE_EXECUTIONMANAGER_CAPTURE
