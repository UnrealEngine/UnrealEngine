// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Task timing: builds a per-frame DAG of tasks for pipeline analysis and frame pacing.
// Nodes are 64-bit handles carrying (frame, thread slot, index).
// Graph operations are recorded into thread-local streams and decoded later, to keep overhead off the task threads.
// Frames live in a ring buffer, so nodes need no ref-counting.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/PlatformTime.h"
#include "Misc/AssertionMacros.h"

#ifndef UE_TASK_TIMING_ENABLE
#define UE_TASK_TIMING_ENABLE 0
#endif

#if UE_TASK_TIMING_ENABLE

namespace UE::Tasks::Timing
{
	// A pipeline stage is a serial resource: it cannot begin frame N+1 until it has finished frame N.
	// Stages are registered at runtime by the modules that own them, since the set is platform-specific.
	// Task-graph workers are deliberately not stages: a pool has no cross-frame ordering, so a long task on one worker bounds nothing.
	enum class EStageKind : uint8
	{
		Generic,
		CpuThread,    // a thread, or an ordered chain of tasks
		GpuQueue,
		Present,      // the display; the pacer's phase reference
	};

	// Opaque; NoStage is every thread's default.
	using FStageId = uint16;
	inline constexpr FStageId NoStage = 0;

	// Ids run from 1 to MaxStages - 1, so an array of this size indexed by FStageId holds every possible stage.
	inline constexpr int32 MaxStages = 64;

	// Frames before a thread's stream slot is recycled and a released stage ID can be reused.
	inline constexpr uint32 FrameRingDepth = 16;

	// Registering an existing name returns the same ID and increments its ref-count.
	// Name is copied and used for reporting only.
	CORE_API FStageId RegisterStage(EStageKind Kind, const TCHAR* Name);

	// Drops a ref and unregisters the stage when the count reaches zero.
	// Call once no node will be minted on the ID into a frame newer than the one open now; frames already opened may still receive them.
	CORE_API void UnregisterStage(FStageId Stage);

	// Binds the calling thread to a stage, so every node it mints is attributed there.
	// Overwrites any previous binding.
	CORE_API void DeclareThreadStage(FStageId Stage);

	// Registers the stage on first use and binds the calling thread to it, for the owning thread's entry point to call.
	// Does not re-bind a thread that already has a stage, so a restart under a new OS thread does not register the name twice.
	CORE_API FStageId DeclareThreadStage(EStageKind Kind, const TCHAR* Name);

	CORE_API const TCHAR* GetStageName(FStageId Stage);
	CORE_API EStageKind   GetStageKind(FStageId Stage);
	CORE_API uint32       GetStageGeneration(FStageId Stage);
	CORE_API int32        GetNumStages();

	class FNodeHandle
	{
	public:
		static constexpr uint32 LocalIndexBits  = 21;
		static constexpr uint32 ThreadSlotBits  = 10;
		static constexpr uint32 NodeIndexBits   = LocalIndexBits + ThreadSlotBits;
		static constexpr uint32 FrameSerialBits = 64 - NodeIndexBits;

		static constexpr uint32 MaxThreadSlots = 1u << ThreadSlotBits;
		static constexpr uint32 MaxLocalIndex  = (1u << LocalIndexBits) - 1;
		static constexpr uint64 NodeIndexMask  = (1ull << NodeIndexBits) - 1;

		// The one slot no thread is given: a handle carrying it is non-null but resolves to no node.
		static constexpr uint32 ReservedSlot = MaxThreadSlots - 1;

		constexpr FNodeHandle() = default;
		constexpr FNodeHandle(std::nullptr_t) {}

		constexpr FNodeHandle(uint64 FrameSerial, uint32 ThreadSlot, uint32 LocalIndex)
			: Value((FrameSerial << NodeIndexBits) | (uint64(ThreadSlot) << LocalIndexBits) | LocalIndex)
		{
		}

		constexpr uint64 GetFrameSerial() const { return Value >> NodeIndexBits; }
		constexpr uint32 GetThreadSlot()  const { return uint32((Value >> LocalIndexBits) & (MaxThreadSlots - 1)); }
		constexpr uint32 GetLocalIndex()  const { return uint32(Value & MaxLocalIndex); }

		// Frame-relative identity; the frame is implied by the stream a record lives in.
		constexpr uint32 GetNodeIndex()   const { return uint32(Value & NodeIndexMask); }

		constexpr uint64 GetValue()       const { return Value; }

		constexpr explicit operator bool() const { return Value != 0; }

		constexpr bool operator == (FNodeHandle RHS) const { return Value == RHS.Value; }
		constexpr bool operator != (FNodeHandle RHS) const { return Value != RHS.Value; }

		static constexpr bool SameFrame(FNodeHandle A, FNodeHandle B)
		{
			return ((A.Value ^ B.Value) >> NodeIndexBits) == 0;
		}

	private:
		uint64 Value = 0;   // FrameSerial starts at 1, so no valid handle is zero
	};

	static_assert(sizeof(FNodeHandle) == sizeof(uint64), "FNodeHandle must stay pointer-sized");
	static_assert(std::is_trivially_copyable_v<FNodeHandle>, "FNodeHandle must be trivially copyable");
	static_assert(std::is_trivially_destructible_v<FNodeHandle>, "FNodeHandle must not need destruction");

	// The decoder replays the writer's state machine (task stack, previous node, per-thread index counter), so only cross-thread references carry node identity.
	// Every writer path that mints a node must emit a record the decoder mints on.
	// A silent mint shifts every later index on that thread, and its edges then land on the wrong nodes undetectably.
	enum class EOp : uint32
	{
		// One word; the subject is implied by the replayed state machine.
		StartNew = 0,       // start a task that had no node yet (mints one)
		EndTop,             // end top-of-stack, and continue the parent if there is one
		Launch,             // split current, mint the launched node plus a continuation
		Pause,
		WaitBegin,
		WaitEnd,

		// Mints a node for CreateNode and nothing else.
		// Untimed: the delta field carries the node's FStageId instead, zero meaning the thread's declared stage.
		Mint,

		// Start and end in one record, for work with no execution to bracket.
		// Mints the completed node, then the running task's continuation, in that order.
		InstantNew,

		// Two words: the second carries a frame-relative node index.
		StartExisting,      // start a task whose node was minted on another thread
		Split,              // explicit subject: FTaskBase::Close splits a node EndTask already popped
		SetStart,
		SetEnd,

		// Two words: the second packs a frame-relative node index and a stage ID.
		// Timed; subject and stage are explicit because the pausing thread never started the node.
		PauseNode,

		// Two words: the second packs the target and prerequisite indices.
		Prereq,

		// Two words: the second carries an absolute timestamp.
		// Emitted at each block start to re-base the stream, and when a delta overflows its field.
		SyncAbsolute,

		// Two words: the second packs a frame-relative node index and a stage ID.
		// Untimed; attributes a node not minted by CreateNode to a stage other than its minting thread's.
		SetStage,

		// Two words: the second carries a frame-relative node index.
		// StartExisting and EndTop in one, for a node minted elsewhere that starts and ends at one instant.
		Instant,

		Num
	};

	// Word 0 packs the opcode in the low bits and a signed timestamp delta in the rest; record length comes from NumWords.
	// Fixed width rather than varint, since the buffers are recycled within FrameRingDepth frames and never leave memory.
	// The delta is signed because RHI-supplied GPU timestamps are not ordered against the recording thread's clock.
	namespace Encoding
	{
		static constexpr uint32 OpcodeBits = 5;
		static constexpr uint64 OpcodeMask = (1ull << OpcodeBits) - 1;
		static constexpr uint32 DeltaBits  = 64 - OpcodeBits;

		static_assert(uint32(EOp::Num) <= (1u << OpcodeBits), "Opcode set no longer fits its field");

		static constexpr int64 MaxDelta =  (int64(1) << (DeltaBits - 1)) - 1;
		static constexpr int64 MinDelta = -(int64(1) << (DeltaBits - 1));

		static constexpr uint64 Encode(EOp Op, int64 Delta)
		{
			return (uint64(Delta) << OpcodeBits) | uint64(Op);
		}

		static constexpr EOp   DecodeOp   (uint64 Word) { return EOp(Word & OpcodeMask); }
		static constexpr int64 DecodeDelta(uint64 Word) { return int64(Word) >> OpcodeBits; }

		// Words per record, indexed by EOp; keep in step with it.
		static constexpr uint8 NumWords[] =
		{
			1, // StartNew
			1, // EndTop
			1, // Launch
			1, // Pause
			1, // WaitBegin
			1, // WaitEnd
			1, // Mint
			1, // InstantNew
			2, // StartExisting
			2, // Split
			2, // SetStart
			2, // SetEnd
			2, // PauseNode
			2, // Prereq
			2, // SyncAbsolute
			2, // SetStage
			2, // Instant
		};
		static_assert(UE_ARRAY_COUNT(NumWords) == uint32(EOp::Num), "NumWords must cover every opcode");

		static constexpr uint32 MaxRecordWords = 2;

		static constexpr uint64 PackPrereq(uint32 TargetIndex, uint32 PrereqIndex)
		{
			return uint64(TargetIndex) | (uint64(PrereqIndex) << FNodeHandle::NodeIndexBits);
		}

		static constexpr uint32 UnpackPrereqTarget(uint64 Word) { return uint32(Word & FNodeHandle::NodeIndexMask); }
		static constexpr uint32 UnpackPrereqSource(uint64 Word) { return uint32((Word >> FNodeHandle::NodeIndexBits) & FNodeHandle::NodeIndexMask); }

		static_assert(2 * FNodeHandle::NodeIndexBits <= 64, "Prereq payload must fit one word");

		static constexpr uint64 PackStage(uint32 NodeIndex, uint16 Stage)
		{
			return uint64(NodeIndex) | (uint64(Stage) << FNodeHandle::NodeIndexBits);
		}

		static constexpr uint32 UnpackStageNode (uint64 Word) { return uint32(Word & FNodeHandle::NodeIndexMask); }
		static constexpr uint16 UnpackStageId   (uint64 Word) { return uint16(Word >> FNodeHandle::NodeIndexBits); }

		static_assert(FNodeHandle::NodeIndexBits + 16 <= 64, "SetStage payload must fit one word");
	}

	namespace Private
	{
		struct FFrameStream;
		struct FThreadRecord;

		// One entry per wait in flight.
		// Tagged with its frame because a thread can interleave tasks from two frames, and the wait exists only in the stream carrying its WaitBegin.
		struct FWaitFloor
		{
			int32  Height      = 0;
			uint64 FrameSerial = 0;
		};

		// Per-thread state, in the header so the entry points can inline their early-outs.
		// Sized to one cache line with the fields every entry point reads at the front; keep the field order.
		struct FStreamTls
		{
			int32  StackDepth        = 0;    // entries above the current wait floor
			uint32 ThreadSlot        = 0;
			uint64 CachedFrameSerial = 0;
			FFrameStream* CachedStream = nullptr;
			FThreadRecord* Record      = nullptr;

			// Pointers, so EndTask and WaitForTaskEnd can rewrite the caller's handle to its continuation.
			TArray<FNodeHandle*> TaskStack;

			// A wait records the depth reached here and restarts StackDepth from zero, so the thread behaves like a free worker until it ends.
			// Entries below the floor stay unreachable only because every TaskStack read is gated on StackDepth being non-zero.
			TArray<FWaitFloor> WaitFloors;
		};

		static_assert(sizeof(FStreamTls) <= 64, "FStreamTls is read on every entry point and must stay within one cache line");

		// Mirrors FMallocBinnedCommon's ThreadSingleton: a raw thread_local pointer avoids a dynamic-initialisation guard on the fast path.
		struct FTls
		{
			// Not exported: Clang on Windows rejects dllimport on a thread_local, so modular builds must read it through Get().
			static thread_local FStreamTls* State;

			static CORE_API FStreamTls& CreateSlow();

			// Callable only from inside Core in modular builds.
			static FORCEINLINE FStreamTls& GetFromState()
			{
				FStreamTls* Ptr = State;
				return LIKELY(Ptr != nullptr) ? *Ptr : CreateSlow();
			}

		#if IS_MONOLITHIC
			static FORCEINLINE FStreamTls& Get()
			{
				return GetFromState();
			}
		#else
			// Modular builds pay a call per entry point; FPlatformTLS would avoid the split but is a real call on some platforms.
			static CORE_API FStreamTls& Get();
		#endif
		};

		// GetFrameCounter's body. Reads the calling thread's state without creating it: a thread that has never entered a tracked task is in no frame.
		// Callable only from inside Core in modular builds, like FTls::GetFromState.
		FORCEINLINE TOptional<uint64> GetFrameCounterFromState()
		{
			const FStreamTls* Tls = FTls::State;
			if (Tls != nullptr && Tls->StackDepth != 0)
			{
				// StackDepth != 0 implies a non-empty TaskStack; GetData() skips Last()'s range check on this hot path.
				return Tls->TaskStack.GetData()[Tls->TaskStack.Num() - 1]->GetFrameSerial() - 1;
			}
			return {};
		}

		CORE_API void LaunchTaskImpl (FNodeHandle& TaskNode, uint64 Cycles);
		CORE_API void StartTaskImpl  (FNodeHandle& TaskNode, uint64 Cycles);
		CORE_API void EndTaskImpl    (FNodeHandle& TaskNode, uint64 Cycles);
		CORE_API void CompleteTaskImpl(FNodeHandle& TaskNode, uint64 Cycles);
		CORE_API void PauseTaskImpl  (FNodeHandle& TaskNode, uint64 Cycles);
		CORE_API void SplitTaskImpl  (FNodeHandle& TaskNode, uint64 Cycles);
		CORE_API bool WaitForTaskBeginImpl(uint64 Cycles);
		CORE_API void WaitForTaskEndImpl  (TConstArrayView<FNodeHandle> TasksToWaitFor, uint64 Cycles);
		CORE_API void AddPrerequisiteImpl (FNodeHandle Target, FNodeHandle Prereq);
	}

	// Advances the frame and opens the game thread's root node for it.
	CORE_API void StartFrame(uint64 FrameCounter);

	// Ends the game thread's root node for the outgoing frame.
	CORE_API void EndFrame();

	CORE_API TOptional<uint64> GetFrameSerial();

	// The frame the calling thread is currently inside, if it is inside one at all. Never creates the thread's task-timing state.
#if IS_MONOLITHIC
	FORCEINLINE TOptional<uint64> GetFrameCounter()
	{
		return Private::GetFrameCounterFromState();
	}
#else
	CORE_API TOptional<uint64> GetFrameCounter();
#endif

	// False during a wait, even inside a task.
	FORCEINLINE bool IsInTrackedTask()
	{
		return Private::FTls::Get().StackDepth != 0;
	}

	// Entry points inline their early-out, so an untracked thread pays a load and a branch with no call and no timestamp.
	// The clock read stays inside the early-out rather than in a default argument, since Cycles64() is not an inlined read everywhere.
	FORCEINLINE void LaunchTask(FNodeHandle& TaskNode)
	{
		if (IsInTrackedTask())
		{
			Private::LaunchTaskImpl(TaskNode, FPlatformTime::Cycles64());
		}
	}

	FORCEINLINE void StartTask(FNodeHandle& TaskNode)
	{
		if (IsInTrackedTask() || TaskNode)
		{
			Private::StartTaskImpl(TaskNode, FPlatformTime::Cycles64());
		}
	}

	FORCEINLINE void EndTask(FNodeHandle& TaskNode)
	{
		if (TaskNode)
		{
			Private::EndTaskImpl(TaskNode, FPlatformTime::Cycles64());
		}
	}

	// StartTask and EndTask in one record and one clock read, for a task with no execution to bracket.
	FORCEINLINE void CompleteTask(FNodeHandle& TaskNode)
	{
		if (IsInTrackedTask() || TaskNode)
		{
			Private::CompleteTaskImpl(TaskNode, FPlatformTime::Cycles64());
		}
	}

	FORCEINLINE void PauseTask(FNodeHandle& TaskNode)
	{
		if (TaskNode)
		{
			Private::PauseTaskImpl(TaskNode, FPlatformTime::Cycles64());
		}
	}

	FORCEINLINE void SplitTask(FNodeHandle& TaskNode)
	{
		if (TaskNode)
		{
			Private::SplitTaskImpl(TaskNode, FPlatformTime::Cycles64());
		}
	}

	// @return true if the caller was inside a tracked task, and so must call WaitForTaskEnd.
	FORCEINLINE bool WaitForTaskBegin()
	{
		if (IsInTrackedTask())
		{
			return Private::WaitForTaskBeginImpl(FPlatformTime::Cycles64());
		}
		return false;
	}

	FORCEINLINE void WaitForTaskEnd(TConstArrayView<FNodeHandle> TasksToWaitFor)
	{
		Private::WaitForTaskEndImpl(TasksToWaitFor, FPlatformTime::Cycles64());
	}

	FORCEINLINE void WaitForTaskEnd(FNodeHandle TaskToWaitFor)
	{
		Private::WaitForTaskEndImpl(MakeArrayView(&TaskToWaitFor, 1), FPlatformTime::Cycles64());
	}

	// Records that Prereq must complete before Target starts; cross-frame edges are dropped.
	FORCEINLINE void AddPrerequisite(FNodeHandle Target, FNodeHandle Prereq)
	{
		if (Target && Prereq && FNodeHandle::SameFrame(Target, Prereq))
		{
			Private::AddPrerequisiteImpl(Target, Prereq);
		}
	}

	// Mints a node in SameFrameAs's frame, for producers that need a node without a task to hang it on.
	CORE_API FNodeHandle CreateNode(FNodeHandle SameFrameAs);

	// As above, but attributed to Stage rather than to the minting thread, e.g. a GPU queue's node minted on a submission thread.
	CORE_API FNodeHandle CreateNode(FNodeHandle SameFrameAs, FStageId Stage);

	// Attributes a node minted by LaunchTask to a stage.
	// The stage carries across continuations, so call this from the thread that will mint them, before it does.
	CORE_API void SetNodeStage(FNodeHandle Node, FStageId Stage);

	CORE_API void SetStartTime(FNodeHandle Node, uint64 Cycles);
	CORE_API void SetEndTime  (FNodeHandle Node, uint64 Cycles);

	// Pauses a node without using the calling thread's task stack, so a producer can pause nodes it never started.
	// Ends Node at Cycles and rewrites it to an unstarted continuation, so the gap until ResumeNode reads as slack.
	// Stage is required because the continuation is minted here and cannot inherit the subject's stage.
	CORE_API void PauseNode(FNodeHandle& Node, FStageId Stage, uint64 Cycles);

	// Starts the continuation PauseNode left behind; equivalent to SetStartTime.
	FORCEINLINE void ResumeNode(FNodeHandle Node, uint64 Cycles)
	{
		SetStartTime(Node, Cycles);
	}

	// Explicit-timestamp forms, for tests and for RHI-supplied GPU timestamps.
	CORE_API void LaunchTask (FNodeHandle& TaskNode, uint64 Cycles);
	CORE_API void StartTask  (FNodeHandle& TaskNode, uint64 Cycles);
	CORE_API void EndTask    (FNodeHandle& TaskNode, uint64 Cycles);
	CORE_API void CompleteTask(FNodeHandle& TaskNode, uint64 Cycles);
	CORE_API void PauseTask  (FNodeHandle& TaskNode, uint64 Cycles);
	CORE_API void SplitTask  (FNodeHandle& TaskNode, uint64 Cycles);
	CORE_API bool WaitForTaskBegin(uint64 Cycles);
	CORE_API void WaitForTaskEnd  (TConstArrayView<FNodeHandle> TasksToWaitFor, uint64 Cycles);

	// Every thread's stream for one frame, replayed into dense structure-of-arrays nodes and edges.
	// Each participating thread gets a dense base for its local indices; map handles with Resolve() rather than reading ThreadBase.
	// Edges are CSR, pointing at prerequisites: the edges into node N are EdgeSources[EdgeOffsets[N] .. EdgeOffsets[N+1]).
	struct FDecodedFrame
	{
		uint64 FrameSerial = 0;

		// False if any participating thread exhausted its local index space for this frame.
		// The frame is then missing records, so discard it rather than half-trust it.
		bool bComplete = true;

		TArray<uint64> StartCycles;              // 0 = never started
		TArray<uint64> EndCycles;                // 0 = never ended

		// NoStage for anything the pacer must not count, such as worker tasks and undeclared threads.
		// Taken from the minting thread's declaration unless the node carries an explicit stage.
		TArray<FStageId> NodeStage;

		TArray<uint32> EdgeOffsets;              // NumNodes() + 1 entries
		TArray<uint32> EdgeSources;

		// Opcode that produced each edge, parallel to EdgeSources; diagnostics only.
		TArray<uint8>  EdgeOp;

		// The game thread's root node for the frame, or INDEX_NONE if it was not seen.
		int32 RootNode = INDEX_NONE;

		// Slot where a block-boundary resync disagreed with the replay, or INDEX_NONE.
		// DesyncLastOp is the last record replayed before the resync, which brackets the writer path responsible.
		int32  DesyncSlot         = INDEX_NONE;
		uint32 DesyncWriterIndex  = 0;
		uint32 DesyncDecoderIndex = 0;
		EOp    DesyncLastOp       = EOp::Num;

		// The first node a StartExisting claimed that had already been started, or INDEX_NONE.
		// This is where index aliasing shows up as it happens rather than as a strange graph afterwards.
		// RestartSlot is the replaying thread; RestartNodeSlot is the node's own, which differs for any launched task.
		int32  RestartNode        = INDEX_NONE;
		int32  RestartSlot        = INDEX_NONE;
		uint32 RestartNodeSlot    = 0;
		uint32 RestartNodeLocal   = 0;
		int32  RestartDepth       = 0;
		uint64 RestartWasStart    = 0;
		uint64 RestartNowStart    = 0;

		// Records replayed per opcode across all threads; diagnostics only.
		uint32 OpCounts[uint32(EOp::Num)] = {};

		int32 NumNodes() const { return StartCycles.Num(); }

		// Dense index for a handle, or INDEX_NONE if it is from another frame or names a node this frame does not contain.
		int32 Resolve(FNodeHandle Handle) const
		{
			if (!Handle || Handle.GetFrameSerial() != FrameSerial)
			{
				return INDEX_NONE;
			}
			return ResolveNodeIndex(Handle.GetNodeIndex());
		}

		CORE_API int32 ResolveNodeIndex(uint32 NodeIndex) const;

		// Prerequisites of a node, as dense indices.
		TArrayView<uint32 const> GetPrerequisites(int32 Node) const
		{
			return MakeArrayView(EdgeSources.GetData() + EdgeOffsets[Node],
			                     EdgeOffsets[Node + 1] - EdgeOffsets[Node]);
		}

		// Per thread slot: the dense base of its nodes (INDEX_NONE if it did not participate) and its node count.
		TArray<int32>  ThreadBase;
		TArray<uint32> ThreadNumNodes;
	};

	// Returns false if the frame has aged out of the ring, or a thread overflowed its index space in it.
	// Decode the frame before the current one, which is still being written to.
	CORE_API bool DecodeFrame(uint64 FrameSerial, FDecodedFrame& Out);

	// Why a critical-path walk produced no path.
	enum class ECriticalPathResult : uint8
	{
		Walked,
		NoRoot,        // the frame's root node was not recovered
		NoSink,        // the sink index does not name a node in this frame
		Cycle,         // a well-formed stream cannot produce one
		Unreachable,   // no chain of prerequisites joins start and sink
	};

	struct FCriticalPath
	{
		uint64 Slack = 0;         // summed gaps between consecutive nodes on the path
		uint64 Work  = 0;         // summed durations of the nodes on the path
		TArray<int32> Path;       // root first, sink last

		ECriticalPathResult Result = ECriticalPathResult::Unreachable;
	};

	// Both return static strings.
	CORE_API TCHAR const* LexToString(ECriticalPathResult Result);
	CORE_API TCHAR const* LexToString(EOp Op);

	// Process-lifetime counts of task ends whose thread's stack held entries from more than one frame.
	// Skipped: the resume looked past another frame's entry; Suppressed: nothing in the ending frame to resume into.
	CORE_API void GetCrossFrameStackCounts(uint32& OutSkipped, uint32& OutSuppressed);

	// Names the nodes forming a cycle, or returns empty if the graph is acyclic.
	// Re-runs the topological pass, so use only for rate-limited diagnostics.
	CORE_API FString DescribeCycle(FDecodedFrame const& Frame);

	// Names nodes with neither a start nor an end record, with their position in the writing thread's range.
	// Such a node usually means the decoder minted more nodes than the writer, leaving spares at the end of that range.
	CORE_API FString DescribeUntimedNodes(FDecodedFrame const& Frame, int32 MaxNodes = 4);

	// Finds the start-to-sink path with the least accumulated slack and reports the work along it; StartNode defaults to the frame root.
	// Returns false if no path was walked, with Out.Result saying why.
	// Builds the frame's topology per call, so prefer ComputeStagePeriods for several paths through one frame.
	CORE_API bool ComputeCriticalPath(FDecodedFrame const& Frame, int32 SinkNode, FCriticalPath& Out, int32 StartNode = INDEX_NONE);

	// A walked path cut at the last node belonging to one stage.
	struct FPathSplit
	{
		int32  Anchor    = INDEX_NONE;   // that node
		uint64 LeadWork  = 0;            // durations of the nodes ahead of it; excludes its own
		uint64 LeadSlack = 0;            // gaps ahead of it, up to its start
	};

	// Cuts a walked path at its last node on Stage, reporting the work and slack ahead of that node.
	// Returns false if the stage has no node on the path.
	// Because the cut lies on the slack-minimising path, Path.Slack - LeadSlack is exactly the slack added after the anchor.
	CORE_API bool SplitPathAtStage(FDecodedFrame const& Frame, FCriticalPath const& Path, FStageId Stage, FPathSplit& Out);

	// Draws one walked path above the Insights timeline on the FramePacing trace channel, as alternating work and slack spans.
	// Call at most once per frame, since the channel carries no path identity; pass FStagePeriods::FramePath.
	CORE_API void EmitFramePacingTrace(FDecodedFrame const& Frame, FCriticalPath const& Path);

	// How long a pipeline stage takes to clear one frame: the longest-work path from its first node in the frame to its last.
	// That includes off-stage work the stage waits on, so it can exceed the stage's own node durations.
	// Work rather than wall-clock span, because span converges on whatever period the pacer imposes.
	struct FStage
	{
		FStageId Id        = NoStage;

		// Endpoints Recurrence is measured between; LastNode is not a deadline anchor, as the presented image need not depend on it.
		int32  FirstNode   = INDEX_NONE;
		int32  LastNode    = INDEX_NONE;
		int32  NumNodes    = 0;

		// Longest-work path from FirstNode to LastNode; zero if the walk found no path.
		uint64 Recurrence  = 0;

		// Sum of the stage's own node durations; a lower bound on Recurrence, used only as a check.
		uint64 Occupancy   = 0;

		// Summed gaps between consecutive nodes on that path; a missed flip shows up here on the GPU stage.
		uint64 Slack = 0;

		// Anything but Walked means Recurrence is zero or an under-read, so reject the sample rather than average it in.
		ECriticalPathResult Result = ECriticalPathResult::Unreachable;

		// Occupancy exceeded Recurrence, so the stage's nodes are not connected in the graph and Recurrence is an under-read.
		bool   bChainBroken = false;
	};

	struct FStagePeriods
	{
		TArray<FStage> Stages;

		// Index into Stages of the slowest, or INDEX_NONE if nothing was measurable.
		int32  Slowest = INDEX_NONE;

		// Recurrence of that stage: the frame period the pipeline can sustain.
		uint64 Period  = 0;

		int32 NumChainBroken = 0;

		// The frame's own path from root to FrameSink; the one to pass to EmitFramePacingTrace.
		FCriticalPath FramePath;

		// The latest-ending node of the latest-ending Present stage.
		// INDEX_NONE for a frame with no flip, which is not a failure - FramePath is then untouched.
		int32 FrameSink = INDEX_NONE;
	};

	// Returns false if the frame holds no measurable stage; Out is cleared first, so Slowest never names an older frame's stage.
	// On failure keep the previous estimate rather than treating the result as zero: a missed frame is not a fast one.
	// The frame must be fully written, since a stage still working on it reads short and nothing here can detect that.
	// The RHI guarantees this by publishing a frame only after its FDynamicRHI::RHICloseTimingFrame token has crossed the pipeline.
	// Also walks the frame's root-to-flip path into Out.FramePath.
	CORE_API bool ComputeStagePeriods(FDecodedFrame const& Frame, FStagePeriods& Out);

	// Publishes trace counters every frame and a per-stage log summary every few hundred.
	// Call only with measurements of closed frames.
	CORE_API void ReportStagePeriods(FStagePeriods const& Periods);

	// Diagnostic: re-decodes a measured frame several frames later and warns if it grew, meaning its stages were measured short.
	// Off by default (r.FramePacing.VerifyFrameClosure), since it pays for a second decode of every frame.
	CORE_API void VerifyFrameClosure(FDecodedFrame const& JustMeasured);

	// Raw-stream statistics for one thread's frame, gathered without decoding.
	struct FStreamStats
	{
		uint32 NumRecords = 0;
		uint32 NumWords   = 0;
		uint32 NumBlocks  = 0;
		uint32 NumNodes   = 0;                       // NextLocalIndex at the time of the query
		uint32 OpCounts[uint32(EOp::Num)] = {};
		uint64 FirstTimestamp = 0;
		uint64 LastTimestamp  = 0;
		bool   bTimestampsMonotonic = true;          // false if any own-clock delta went backwards

		// Batch-launch shape, to size the saving from collapsing each run into one continuation.
		// A run is two or more consecutive Launch records, as a ParallelFor emits.
		uint32 NumLaunchRuns    = 0;
		uint32 LaunchesInRuns   = 0;
		uint32 MaxLaunchRun     = 0;
		uint32 NodesSavedByBatch = 0;                // sum of (RunLength - 1) over those runs

		// Timestamp error collapsing would introduce, bounded by each run's span.
		uint64 LaunchRunSpanTotal = 0;               // cycles, summed over runs
		uint64 LaunchRunSpanMax   = 0;               // cycles, worst single run
	};

	// Stats for the calling thread's stream; returns false if the frame is no longer in the ring.
	CORE_API bool GetStreamStats(uint64 FrameSerial, FStreamStats& OutStats);

	// Records dropped because a thread exhausted its local index space in one frame; non-zero means the index is too narrow.
	CORE_API uint64 GetNumIndexOverflows();

#if WITH_TESTS
	namespace Testing
	{
		// Lets one real thread stand in for several logical ones, so cross-thread DAG shapes can be tested deterministically.
		// Each owns a real thread slot whose record outlives it, so its frames stay decodable.
		// Slots are never recycled, and a handle can name only 1024.
		class FVirtualThread
		{
			friend class FVirtualThreadScope;
			void* State = nullptr;

		public:
			CORE_API FVirtualThread();
			CORE_API ~FVirtualThread();

			FVirtualThread(FVirtualThread const&) = delete;
			FVirtualThread& operator = (FVirtualThread const&) = delete;
		};

		// Makes a virtual thread current for the scope's lifetime, restoring the previous one on exit; scopes nest.
		class FVirtualThreadScope
		{
			void* Saved = nullptr;

		public:
			CORE_API explicit FVirtualThreadScope(FVirtualThread& Thread);
			CORE_API ~FVirtualThreadScope();

			FVirtualThreadScope(FVirtualThreadScope const&) = delete;
			FVirtualThreadScope& operator = (FVirtualThreadScope const&) = delete;
		};
	}
#endif
}

#endif // UE_TASK_TIMING_ENABLE
