// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tasks/TaskTiming.h"

#if UE_TASK_TIMING_ENABLE

#include "Algo/Count.h"
#include "Algo/Reverse.h"
#include "Containers/BitArray.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "HAL/CriticalSection.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformProcess.h"
#include "HAL/ThreadSingleton.h"
#include "HAL/UnrealMemory.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/TypeCompatibleBytes.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/Trace.h"
#include "Trace/Trace.inl"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogTaskTiming, Display, All);

namespace FramePacing
{
	UE_TRACE_CHANNEL(FramePacingChannel, "The frame pacer's critical path, drawn above the Insights timeline as alternating work and slack spans.");

	UE_TRACE_EVENT_BEGIN(FramePacing, Frame)
		UE_TRACE_EVENT_FIELD(uint64, FrameNumber)
	UE_TRACE_EVENT_END()

	UE_TRACE_EVENT_BEGIN(FramePacing, RegisterStage)
		UE_TRACE_EVENT_FIELD(uint64, ID)
		UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Name)
	UE_TRACE_EVENT_END()

	UE_TRACE_EVENT_BEGIN(FramePacing, Event)
		UE_TRACE_EVENT_FIELD(uint64, StartTimestamp)
		UE_TRACE_EVENT_FIELD(uint64, EndTimestamp)
		UE_TRACE_EVENT_FIELD(uint64, StageID)
		UE_TRACE_EVENT_FIELD(bool, IsSlack)
	UE_TRACE_EVENT_END()
}

namespace UE::Tasks::Timing
{
	namespace Private
	{
		// One block list per (thread, frame); only the owning thread appends, so the cursor needs no synchronisation.
		struct FStreamBlock
		{
			static constexpr uint32 BlockBytes   = 16 * 1024;
			static constexpr uint32 NumDataWords = (BlockBytes / sizeof(uint64)) - 3;

			FStreamBlock* Next = nullptr;

			// Links retired lists by their heads, since a decode may still be following Next through them.
			FStreamBlock* NextRetired = nullptr;

			uint32 NumUsedWords = 0;        // set when the block is retired from the cursor
			uint32 Unused = 0;
			uint64 Data[NumDataWords];
		};
		static_assert(sizeof(FStreamBlock) == FStreamBlock::BlockBytes, "FStreamBlock must be exactly one block");

		// Capped so one pathological frame cannot permanently inflate the resident set (at most 4 MiB).
		static FCriticalSection GBlockPoolCS;
		static FStreamBlock* GBlockPoolHead = nullptr;
		static int32 GBlockPoolNum = 0;
		static constexpr int32 GMaxPooledBlocks = 256;

		// Blocks evicted from a ring slot mid-decode, kept out of the pool until the decode finishes because it walks them by raw pointer.
		static FStreamBlock* GRetiredBlockHead = nullptr;

		static FStreamBlock* AcquireBlock()
		{
			{
				FScopeLock Lock(&GBlockPoolCS);
				if (FStreamBlock* Block = GBlockPoolHead)
				{
					GBlockPoolHead = Block->Next;
					--GBlockPoolNum;
					Block->Next = nullptr;
					Block->NumUsedWords = 0;
					return Block;
				}
			}

			// Otherwise charged to whichever subsystem's scope happens to start or wait on a task.
			LLM_SCOPE_BYNAME(TEXT("Trace/TaskTiming"));
			FStreamBlock* Block = (FStreamBlock*)FMemory::Malloc(sizeof(FStreamBlock), alignof(FStreamBlock));
			Block->Next = nullptr;
			Block->NextRetired = nullptr;
			Block->NumUsedWords = 0;
			return Block;
		}

		static void ReleaseBlocks(FStreamBlock* Head)
		{
			FStreamBlock* Overflow = nullptr;
			{
				FScopeLock Lock(&GBlockPoolCS);
				while (Head != nullptr && GBlockPoolNum < GMaxPooledBlocks)
				{
					FStreamBlock* Next = Head->Next;
					Head->Next = GBlockPoolHead;
					GBlockPoolHead = Head;
					++GBlockPoolNum;
					Head = Next;
				}
				Overflow = Head;
			}

			while (Overflow != nullptr)
			{
				FStreamBlock* Next = Overflow->Next;
				FMemory::Free(Overflow);
				Overflow = Next;
			}
		}

		// Chained by the head and left otherwise untouched: splicing onto the tail would run a decode walking this list on into the previous one.
		// Several threads can evict the frame under decode, and a decode ending as a writer retires leaves that list here for the next one.
		static void RetireBlocks(FStreamBlock* Head)
		{
			if (Head == nullptr)
			{
				return;
			}

			FScopeLock Lock(&GBlockPoolCS);
			Head->NextRetired = GRetiredBlockHead;
			GRetiredBlockHead = Head;
		}

		static void ReleaseRetiredBlocks()
		{
			FStreamBlock* Head = nullptr;
			{
				FScopeLock Lock(&GBlockPoolCS);
				Head = GRetiredBlockHead;
				GRetiredBlockHead = nullptr;
			}

			while (Head != nullptr)
			{
				FStreamBlock* NextList = Head->NextRetired;
				Head->NextRetired = nullptr;
				ReleaseBlocks(Head);
				Head = NextList;
			}
		}

		// Far enough from any clock reading that the first delta overflows, so EmitTimed's re-base escape emits the opening absolute timestamp.
		static constexpr uint64 NoTimestampYet = uint64(1) << 62;

		struct FFrameStream
		{
			// Atomic for the BindStream/DecodeFrame handover; every other access is relaxed.
			std::atomic<uint64> FrameSerial{ 0 };

			FStreamBlock* Blocks = nullptr;   // newest first; older blocks carry their word count
			uint64* Cursor    = nullptr;
			uint64* CursorEnd = nullptr;
			uint64* BlockData = nullptr;      // start of the newest block

			uint64 LastTimestamp = NoTimestampYet;

			uint32 NextLocalIndex = 0;
			uint32 NumBlocks = 0;

			// Local index space ran out, so the frame is incomplete and must be discarded.
			bool bPoisoned = false;

			// The zero serial brackets the clears, so a decoder that reads a half-cleared field sees the serial change and drops the slot.
			[[nodiscard]] FStreamBlock* Detach(uint64 InFrameSerial)
			{
				FStreamBlock* Old = Blocks;

				FrameSerial.store(0, std::memory_order_seq_cst);

				Blocks         = nullptr;
				Cursor         = nullptr;
				CursorEnd      = nullptr;
				BlockData      = nullptr;
				LastTimestamp  = NoTimestampYet;
				NextLocalIndex = 0;
				NumBlocks      = 0;
				bPoisoned      = false;

				FrameSerial.store(InFrameSerial, std::memory_order_seq_cst);

				return Old;
			}

			void Reset(uint64 InFrameSerial)
			{
				ReleaseBlocks(Detach(InFrameSerial));
			}
		};

		// Written under GStageRegistryCS and read lock-free by the measuring thread, so reader-visible fields are atomic.
		// A released id is retired, not cleared: it is reused only by the same name and kind, or once FrameRingDepth frames have passed.
		struct FStageEntry
		{
			static constexpr int32 NameCapacity = 32;

			// The last element only ever holds the terminator, so a reader racing a reuse sees a torn name, not an unterminated one.
			TCHAR Name[NameCapacity] = {};

			std::atomic<EStageKind> Kind{ EStageKind::Generic };

			// Bumped on reuse under another name or kind, and stored last with release so a reader seeing it sees the matching name and kind.
			std::atomic<uint32> Generation{ 0 };

			// Under GStageRegistryCS; RetiredAt is GFrameSerial when RefCount last hit zero.
			int32  RefCount  = 0;
			uint64 RetiredAt = 0;
		};

		static FStageEntry GStages[MaxStages];
		static std::atomic<int32> GNumStages{ 1 };   // index 0 is NoStage, permanently empty
		static FCriticalSection GStageRegistryCS;

		struct alignas(PLATFORM_CACHE_LINE_SIZE) FThreadRecord
		{
			std::atomic<FStageId> StageId{ NoStage };

			// A handle older than the ring stops resolving, as a cross-frame one does - only here it is counted.
			static constexpr uint32 RingSize = FrameRingDepth;

			FFrameStream Ring[RingSize];

			// Sink for writes naming a frame the ring has already recycled; never read, so a late producer drops instead of corrupting a live frame.
			FFrameStream Discard;
		};

		static std::atomic<FThreadRecord*> GThreadRecords[FNodeHandle::MaxThreadSlots] = {};
		static std::atomic<uint32> GNextThreadSlot{ 0 };
		static std::atomic<uint64> GFrameSerial{ 0 };

		// The frame a decode is walking, whose evicted blocks a writer must retire rather than release.
		static constexpr uint64 NoFrameUnderDecode = MAX_uint64;
		static std::atomic<uint64> GFrameUnderDecode{ NoFrameUnderDecode };
		static std::atomic<uint64> GNumIndexOverflows{ 0 };
		static std::atomic<uint64> GNumSlotExhaustions{ 0 };

		// One per stream opened plus genuine delta overflows; far more than the (thread, frame) pairs seen means the delta field is too narrow.
		static std::atomic<uint64> GNumRebases{ 0 };

		// Must stay zero: anything else means a frame was published for measurement while a thread was still writing to it.
		static std::atomic<uint64> GNumFramesGrewAfterClose{ 0 };

		static bool GVerifyFrameClosure = false;
		static FAutoConsoleVariableRef CVarVerifyFrameClosure(
			TEXT("r.FramePacing.VerifyFrameClosure"),
			GVerifyFrameClosure,
			TEXT("Diagnostic. Re-decodes each measured frame several frames later and warns if it grew, ")
			TEXT("which would mean a thread was still writing to a frame the RHI had published as finished. ")
			TEXT("Costs a second decode per frame.")
		);

		static bool GVerifyCriticalPath = false;
		static FAutoConsoleVariableRef CVarVerifyCriticalPath(
			TEXT("r.FramePacing.VerifyCriticalPath"),
			GVerifyCriticalPath,
			TEXT("Diagnostic. Re-walks every path the stage measurement finds using the standalone ")
			TEXT("single-query walk, and warns if the two disagree. Checks the shared topological pass ")
			TEXT("against real device graphs rather than hand-built ones. Costs roughly what the ")
			TEXT("measurement cost before it was consolidated, so it is not for the steady state.")
		);

		static bool GLogTaskTiming = false;
		static FAutoConsoleVariableRef CVarLogTaskTiming(
			TEXT("r.FramePacing.LogTaskTiming"),
			GLogTaskTiming,
			TEXT("Diagnostic. Logs the stream's own self-check from the game thread every 300 frames: ")
			TEXT("record and op counts for the frame just closed, then a decode of it reporting orphans, ")
			TEXT("unreachable nodes and non-monotonic timestamps. Off by default because it is several ")
			TEXT("hundred record reads and a full decode, not just the log lines.")
		);

		// GRootNode is rewritten to each continuation, so by the end of the frame it names the tail of the game thread's chain.
		// GFrameRoots keeps the heads for the decoder, one per ring slot; nothing else may pass one to the recording API.
		static FNodeHandle GRootNode;
		static std::atomic<FNodeHandle> GFrameRoots[FThreadRecord::RingSize];

		static std::atomic<uint32> GCrossFrameStackSkips{ 0 };
		static std::atomic<uint32> GCrossFrameStackMisses{ 0 };

		thread_local FStreamTls* FTls::State = nullptr;

	#if !IS_MONOLITHIC
		FStreamTls& FTls::Get()
		{
			return GetFromState();
		}
	#endif

		// Stands in for a thread's state once FTlsAutoCleanup has destroyed it, where a null would have CreateSlow rebuild one.
		// The main thread's cleanup runs before static destructors, which still reach the entry points (e.g. ~FRHICommandListExecutor
		// dispatching a task), and registering a rebuilt state then writes into the destroyed cleanup list.
		// Never destroyed, and untracked like a slot-exhausted thread, so nothing it mints can resolve.
		static FStreamTls& GetRetiredTls()
		{
			thread_local TTypeCompatibleBytes<FStreamTls> Storage;
			thread_local bool bConstructed = false;

			if (!bConstructed)
			{
				FStreamTls* Tls = new (&Storage) FStreamTls();
				Tls->ThreadSlot = FNodeHandle::ReservedSlot;
				bConstructed = true;
			}
			return *Storage.GetTypedPtr();
		}

		class FStreamTlsOwner : public FTlsAutoCleanup
		{
		public:
			FStreamTls State;

			virtual ~FStreamTlsOwner() override
			{
				if (FTls::State == &State)
				{
					FTls::State = &GetRetiredTls();
				}
			}
		};

		// Shared with FVirtualThread, which needs a genuine slot: two states on one slot would merge their node index spaces.
		static void InitTls(FStreamTls& Tls)
		{
			LLM_SCOPE_BYNAME(TEXT("Trace/TaskTiming"));
			Tls.TaskStack.Reserve(32);
			Tls.WaitFloors.Reserve(8);

			const uint32 Slot = GNextThreadSlot.fetch_add(1, std::memory_order_relaxed);
			if (Slot < FNodeHandle::ReservedSlot)
			{
				FThreadRecord* Record = (FThreadRecord*)FMemory::Malloc(sizeof(FThreadRecord), alignof(FThreadRecord));
				new (Record) FThreadRecord();

				Tls.ThreadSlot = Slot;
				Tls.Record = Record;
				GThreadRecords[Slot].store(Record, std::memory_order_release);
			}
			else
			{
				// Slots exhausted: the reserved slot never resolves, so nothing minted here can alias a live thread.
				GNumSlotExhaustions.fetch_add(1, std::memory_order_relaxed);
				Tls.ThreadSlot = FNodeHandle::ReservedSlot;
				Tls.Record = nullptr;
			}
		}

		FStreamTls& FTls::CreateSlow()
		{
			LLM_SCOPE_BYNAME(TEXT("Trace/TaskTiming"));
			FStreamTlsOwner* Owner = new FStreamTlsOwner;
			Owner->Register();

			FStreamTls& Tls = Owner->State;
			InitTls(Tls);

			FTls::State = &Tls;
			return Tls;
		}

		FORCENOINLINE static FFrameStream& BindStream(FStreamTls& Tls, uint64 FrameSerial)
		{
			FThreadRecord* Record = Tls.Record;
			if (UNLIKELY(Record == nullptr))
			{
				// Slot-exhausted thread: a throwaway stream gives the state machine somewhere to write.
				static thread_local FFrameStream Sink;
				if (Sink.FrameSerial.load(std::memory_order_relaxed) != FrameSerial)
				{
					Sink.Reset(FrameSerial);
				}
				Tls.CachedFrameSerial = FrameSerial;
				Tls.CachedStream = &Sink;
				return Sink;
			}

			FFrameStream& Slot = Record->Ring[FrameSerial % FThreadRecord::RingSize];
			const uint64 SlotSerial = Slot.FrameSerial.load(std::memory_order_relaxed);

			if (SlotSerial == FrameSerial)
			{
				Tls.CachedFrameSerial = FrameSerial;
				Tls.CachedStream = &Slot;
				return Slot;
			}

			// A slot holding a newer frame proves this one is at least RingSize stale, so a late producer is safe with no global read and no lock.
			if (SlotSerial > FrameSerial)
			{
				FFrameStream& Sink = Record->Discard;
				if (Sink.FrameSerial.load(std::memory_order_relaxed) != FrameSerial)
				{
					Sink.Reset(FrameSerial);
				}
				Tls.CachedFrameSerial = FrameSerial;
				Tls.CachedStream = &Sink;
				return Sink;
			}

			// Take the slot over; a decoder may be walking its old blocks by raw pointer, in which case they are retired rather than released.
			// Detach publishes the serial before GFrameUnderDecode is read and the decoder does the reverse, so seq_cst guarantees one side sees the other.
			FStreamBlock* Old = Slot.Detach(FrameSerial);

			if (UNLIKELY(GFrameUnderDecode.load(std::memory_order_seq_cst) == SlotSerial))
			{
				RetireBlocks(Old);
			}
			else
			{
				ReleaseBlocks(Old);
			}

			Tls.CachedFrameSerial = FrameSerial;
			Tls.CachedStream = &Slot;
			return Slot;
		}

		FORCEINLINE static FFrameStream& GetStream(FStreamTls& Tls, uint64 FrameSerial)
		{
			if (LIKELY(Tls.CachedFrameSerial == FrameSerial))
			{
				return *Tls.CachedStream;
			}
			return BindStream(Tls, FrameSerial);
		}

		FORCENOINLINE static uint64* ReserveNewBlock(FFrameStream& Stream, uint32 NumWords);

		FORCEINLINE static uint64* Reserve(FFrameStream& Stream, uint32 NumWords)
		{
			uint64* P = Stream.Cursor;
			if (LIKELY(P + NumWords <= Stream.CursorEnd))
			{
				Stream.Cursor = P + NumWords;
				return P;
			}
			return ReserveNewBlock(Stream, NumWords);
		}

		// Word 0 carries the thread's node counter instead of a delta, giving the decoder a resync check at every block boundary.
		static void EmitSyncAbsolute(FFrameStream& Stream, uint64 Cycles)
		{
			uint64* P = Reserve(Stream, 2);
			P[0] = uint64(EOp::SyncAbsolute) | (uint64(Stream.NextLocalIndex) << Encoding::OpcodeBits);
			P[1] = Cycles;
			Stream.LastTimestamp = Cycles;
		}

		FORCENOINLINE static uint64* ReserveNewBlock(FFrameStream& Stream, uint32 NumWords)
		{
			if (Stream.Blocks != nullptr)
			{
				Stream.Blocks->NumUsedWords = uint32(Stream.Cursor - Stream.BlockData);
			}

			FStreamBlock* Block = AcquireBlock();
			Block->Next = Stream.Blocks;
			Stream.Blocks = Block;
			++Stream.NumBlocks;

			Stream.BlockData = Block->Data;
			Stream.Cursor    = Block->Data;
			Stream.CursorEnd = Block->Data + FStreamBlock::NumDataWords;

			// Re-base at every block so a truncated tail cannot change what the rest means.
			// Skipped for the first block, which has no timestamp yet; EmitTimed's escape supplies the opening one.
			if (Stream.LastTimestamp != NoTimestampYet)
			{
				uint64* Sync = Stream.Cursor;
				Stream.Cursor += 2;
				Sync[0] = uint64(EOp::SyncAbsolute) | (uint64(Stream.NextLocalIndex) << Encoding::OpcodeBits);
				Sync[1] = Stream.LastTimestamp;
			}

			uint64* P = Stream.Cursor;
			checkf(P + NumWords <= Stream.CursorEnd, TEXT("Record does not fit an empty stream block"));
			Stream.Cursor = P + NumWords;
			return P;
		}

		FORCEINLINE static void EmitTimed(FFrameStream& Stream, EOp Op, uint64 Cycles)
		{
			int64 Delta = int64(Cycles - Stream.LastTimestamp);

			// Cannot happen with any plausible clock, but a delta that will not fit must re-base rather than truncate into a silently wrong DAG.
			if (UNLIKELY(Delta > Encoding::MaxDelta || Delta < Encoding::MinDelta))
			{
				GNumRebases.fetch_add(1, std::memory_order_relaxed);
				EmitSyncAbsolute(Stream, Cycles);
				Delta = 0;
			}

			// Reserve before advancing the clock: a new block's re-base writes LastTimestamp, which must be the value this delta was taken against.
			uint64* P = Reserve(Stream, 1);
			Stream.LastTimestamp = Cycles;
			P[0] = Encoding::Encode(Op, Delta);
		}

		FORCEINLINE static void EmitTimed(FFrameStream& Stream, EOp Op, uint64 Cycles, uint64 Payload)
		{
			int64 Delta = int64(Cycles - Stream.LastTimestamp);

			if (UNLIKELY(Delta > Encoding::MaxDelta || Delta < Encoding::MinDelta))
			{
				GNumRebases.fetch_add(1, std::memory_order_relaxed);
				EmitSyncAbsolute(Stream, Cycles);
				Delta = 0;
			}

			// Reserve before advancing the clock - see the one-word form above.
			uint64* P = Reserve(Stream, 2);
			Stream.LastTimestamp = Cycles;
			P[0] = Encoding::Encode(Op, Delta);
			P[1] = Payload;
		}

		FORCEINLINE static FNodeHandle MintNode(FStreamTls& Tls, FFrameStream& Stream)
		{
			if (UNLIKELY(Stream.NextLocalIndex > FNodeHandle::MaxLocalIndex))
			{
				if (!Stream.bPoisoned)
				{
					Stream.bPoisoned = true;
					GNumIndexOverflows.fetch_add(1, std::memory_order_relaxed);
				}
				// Non-null so every End/Pause/Split still pops; the reserved slot makes it resolve to nothing.
				return FNodeHandle(Stream.FrameSerial.load(std::memory_order_relaxed), FNodeHandle::ReservedSlot, 0);
			}

			return FNodeHandle(Stream.FrameSerial.load(std::memory_order_relaxed), Tls.ThreadSlot, Stream.NextLocalIndex++);
		}

		static void PushWaitFloor(FStreamTls& Tls, uint64 FrameSerial)
		{
			Tls.WaitFloors.Push(FWaitFloor{ Tls.TaskStack.Num(), FrameSerial });
			Tls.StackDepth = 0;
		}

		static void PopWaitFloor(FStreamTls& Tls)
		{
			check(Tls.WaitFloors.Num());

			// Anything the thread started and left unfinished during the wait is dropped.
			const FWaitFloor Floor = Tls.WaitFloors.Pop(EAllowShrinking::No);
			Tls.TaskStack.SetNum(Floor.Height, EAllowShrinking::No);
			Tls.StackDepth = Floor.Height - (Tls.WaitFloors.Num() ? Tls.WaitFloors.Last().Height : 0);
		}

		// The nearest entry below in the ending node's own frame, honouring only wait floors recorded in that frame.
		// The decoder sees only that frame's entries, so filtering here keeps the writer's and decoder's mint counts equal.
		static FNodeHandle* FindResumeParent(FStreamTls& Tls, uint64 FrameSerial)
		{
			int32 Floor = 0;
			for (int32 At = Tls.WaitFloors.Num() - 1; At >= 0; --At)
			{
				if (Tls.WaitFloors[At].FrameSerial == FrameSerial)
				{
					Floor = Tls.WaitFloors[At].Height;
					break;
				}
			}

			// Fast path: ordinary nesting, where the top of the stack is the parent.
			const int32 Top = Tls.TaskStack.Num() - 1;
			if (LIKELY(Top >= Floor && Tls.TaskStack[Top]->GetFrameSerial() == FrameSerial))
			{
				return Tls.TaskStack[Top];
			}

			// Only reached by a thread holding more than one frame at once.
			for (int32 At = Top - 1; At >= Floor; --At)
			{
				FNodeHandle* Entry = Tls.TaskStack[At];
				if (Entry->GetFrameSerial() == FrameSerial)
				{
					GCrossFrameStackSkips.fetch_add(1, std::memory_order_relaxed);
					return Entry;
				}
			}

			if (Top >= Floor)
			{
				GCrossFrameStackMisses.fetch_add(1, std::memory_order_relaxed);
			}
			return nullptr;
		}

		// Mirrored by DecodeFrame's replay: mint counts and order must match it exactly.
		// Every path emits its record before minting, so a block boundary's recorded counter matches the decoder's at that point.
		void StartTaskImpl(FNodeHandle& TaskNode, uint64 Cycles)
		{
			FStreamTls& Tls = FTls::Get();

			if (LIKELY(TaskNode))
			{
				// Routed by the node's own frame: the payload is a bare index, which in another frame's stream would name a different node.
				// Whether it nests is left to the decoder, which alone knows what this thread has running in that frame.
				FFrameStream& Stream = GetStream(Tls, TaskNode.GetFrameSerial());
				EmitTimed(Stream, EOp::StartExisting, Cycles, TaskNode.GetNodeIndex());
			}
			else
			{
				check(Tls.StackDepth != 0);
				FNodeHandle& Current = *Tls.TaskStack.Last();
				FFrameStream& Stream = GetStream(Tls, Current.GetFrameSerial());

				EmitTimed(Stream, EOp::StartNew, Cycles);
				TaskNode = MintNode(Tls, Stream);
			}

			Tls.TaskStack.Push(&TaskNode);
			++Tls.StackDepth;
		}

		void EndTaskImpl(FNodeHandle& TaskNode, uint64 Cycles)
		{
			FStreamTls& Tls = FTls::Get();

			check(Tls.StackDepth != 0);
			check(*Tls.TaskStack.Last() == TaskNode);

			const uint64 FrameSerial = TaskNode.GetFrameSerial();
			FFrameStream& Stream = GetStream(Tls, FrameSerial);

			Tls.TaskStack.Pop(EAllowShrinking::No);
			--Tls.StackDepth;

			// One record whether or not a parent resumes; the decoder decides from its own stack depth, as this does.
			EmitTimed(Stream, EOp::EndTop, Cycles);

			if (FNodeHandle* Parent = FindResumeParent(Tls, FrameSerial))
			{
				*Parent = MintNode(Tls, Stream);
			}
		}

		void CompleteTaskImpl(FNodeHandle& TaskNode, uint64 Cycles)
		{
			FStreamTls& Tls = FTls::Get();

			if (LIKELY(TaskNode))
			{
				// Routed by its own frame, as StartExisting is; nothing is pushed or popped, so FindResumeParent sees what EndTask would leave.
				const uint64 FrameSerial = TaskNode.GetFrameSerial();
				FFrameStream& Stream = GetStream(Tls, FrameSerial);
				EmitTimed(Stream, EOp::Instant, Cycles, TaskNode.GetNodeIndex());

				if (FNodeHandle* Parent = FindResumeParent(Tls, FrameSerial))
				{
					*Parent = MintNode(Tls, Stream);
				}
			}
			else
			{
				check(Tls.StackDepth != 0);
				FNodeHandle& Current = *Tls.TaskStack.Last();
				FFrameStream& Stream = GetStream(Tls, Current.GetFrameSerial());

				EmitTimed(Stream, EOp::InstantNew, Cycles);
				TaskNode = MintNode(Tls, Stream);
				Current  = MintNode(Tls, Stream);
			}
		}

		void LaunchTaskImpl(FNodeHandle& TaskNode, uint64 Cycles)
		{
			FStreamTls& Tls = FTls::Get();

			if (Tls.StackDepth == 0)
			{
				return;
			}

			FNodeHandle& Current = *Tls.TaskStack.Last();
			FFrameStream& Stream = GetStream(Tls, Current.GetFrameSerial());

			check(!TaskNode);

			EmitTimed(Stream, EOp::Launch, Cycles);
			TaskNode = MintNode(Tls, Stream);
			Current  = MintNode(Tls, Stream);
		}

		void PauseTaskImpl(FNodeHandle& TaskNode, uint64 Cycles)
		{
			FStreamTls& Tls = FTls::Get();

			check(Tls.StackDepth != 0);
			check(*Tls.TaskStack.Last() == TaskNode);

			FFrameStream& Stream = GetStream(Tls, TaskNode.GetFrameSerial());

			Tls.TaskStack.Pop(EAllowShrinking::No);
			--Tls.StackDepth;

			EmitTimed(Stream, EOp::Pause, Cycles);
			TaskNode = MintNode(Tls, Stream);
		}

		void SplitTaskImpl(FNodeHandle& TaskNode, uint64 Cycles)
		{
			FStreamTls& Tls = FTls::Get();

			FFrameStream& Stream = GetStream(Tls, TaskNode.GetFrameSerial());

			EmitTimed(Stream, EOp::Split, Cycles, TaskNode.GetNodeIndex());
			TaskNode = MintNode(Tls, Stream);
		}

		bool WaitForTaskBeginImpl(uint64 Cycles)
		{
			FStreamTls& Tls = FTls::Get();

			if (Tls.StackDepth == 0)
			{
				return false;
			}

			FNodeHandle& Current = *Tls.TaskStack.Last();
			const uint64 FrameSerial = Current.GetFrameSerial();
			FFrameStream& Stream = GetStream(Tls, FrameSerial);
			EmitTimed(Stream, EOp::WaitBegin, Cycles);

			PushWaitFloor(Tls, FrameSerial);

			return true;
		}

		void WaitForTaskEndImpl(TConstArrayView<FNodeHandle> TasksToWaitFor, uint64 Cycles)
		{
			FStreamTls& Tls = FTls::Get();

			check(Tls.WaitFloors.Num());
			check(Tls.StackDepth == 0);   // everything started during the wait has ended

			PopWaitFloor(Tls);

			FNodeHandle& Current = *Tls.TaskStack.Last();
			FFrameStream& Stream = GetStream(Tls, Current.GetFrameSerial());

			EmitTimed(Stream, EOp::WaitEnd, Cycles);

			const FNodeHandle Continuation = MintNode(Tls, Stream);

			for (FNodeHandle Awaited : TasksToWaitFor)
			{
				if (Awaited && FNodeHandle::SameFrame(Continuation, Awaited))
				{
					uint64* P = Reserve(Stream, 2);
					P[0] = Encoding::Encode(EOp::Prereq, 0);
					P[1] = Encoding::PackPrereq(Continuation.GetNodeIndex(), Awaited.GetNodeIndex());
				}
			}

			Current = Continuation;
		}

		void AddPrerequisiteImpl(FNodeHandle Target, FNodeHandle Prereq)
		{
			FStreamTls& Tls = FTls::Get();
			FFrameStream& Stream = GetStream(Tls, Target.GetFrameSerial());

			uint64* P = Reserve(Stream, 2);
			P[0] = Encoding::Encode(EOp::Prereq, 0);
			P[1] = Encoding::PackPrereq(Target.GetNodeIndex(), Prereq.GetNodeIndex());
		}
	}

	void EndFrame()
	{
		using namespace Private;
		check(IsInGameThread());

		if (GRootNode)
		{
			EndTaskImpl(GRootNode, FPlatformTime::Cycles64());
		}
	}

	void StartFrame(uint64 FrameCounter)
	{
		using namespace Private;
		check(IsInGameThread());

		// Offset by one so serial 0 stays "no frame", which is what makes a zero handle null.
		const uint64 Serial = FrameCounter + 1;
		GFrameSerial.store(Serial, std::memory_order_relaxed);

		static uint64 NextStatsDump = 300;
		if (GLogTaskTiming && FrameCounter >= NextStatsDump)
		{
			NextStatsDump = FrameCounter + 300;

			// Serial - 1 is the frame just closed above, not the one about to open.
			FStreamStats Stats;
			if (GetStreamStats(Serial - 1, Stats))
			{
				UE_LOGF(LogTaskTiming, Display,
					"game thread frame %llu: %u records / %u words / %u blocks, %u nodes, span %.3f ms, monotonic %d | overflows %llu rebases %llu slots-exhausted %llu threads %u",
					FrameCounter, Stats.NumRecords, Stats.NumWords, Stats.NumBlocks, Stats.NumNodes,
					double(Stats.LastTimestamp - Stats.FirstTimestamp) * FPlatformTime::GetSecondsPerCycle64() * 1000.0,
					Stats.bTimestampsMonotonic ? 1 : 0,
					GNumIndexOverflows.load(std::memory_order_relaxed),
					GNumRebases.load(std::memory_order_relaxed),
					GNumSlotExhaustions.load(std::memory_order_relaxed),
					GNextThreadSlot.load(std::memory_order_relaxed));

				UE_LOGF(LogTaskTiming, Display,
					"  ops: StartNew %u EndTop %u Launch %u Pause %u WaitBegin %u WaitEnd %u Mint %u StartExisting %u Split %u SetStart %u SetEnd %u Prereq %u Sync %u Instant %u InstantNew %u",
					Stats.OpCounts[uint32(EOp::StartNew)],      Stats.OpCounts[uint32(EOp::EndTop)],
					Stats.OpCounts[uint32(EOp::Launch)],        Stats.OpCounts[uint32(EOp::Pause)],
					Stats.OpCounts[uint32(EOp::WaitBegin)],     Stats.OpCounts[uint32(EOp::WaitEnd)],
					Stats.OpCounts[uint32(EOp::Mint)],
					Stats.OpCounts[uint32(EOp::StartExisting)], Stats.OpCounts[uint32(EOp::Split)],
					Stats.OpCounts[uint32(EOp::SetStart)],      Stats.OpCounts[uint32(EOp::SetEnd)],
					Stats.OpCounts[uint32(EOp::Prereq)],        Stats.OpCounts[uint32(EOp::SyncAbsolute)],
					Stats.OpCounts[uint32(EOp::Instant)],       Stats.OpCounts[uint32(EOp::InstantNew)]);

				const double CyclesToMicroseconds = FPlatformTime::GetSecondsPerCycle64() * 1000000.0;
				UE_LOGF(LogTaskTiming, Display,
					"  launch runs: %u runs covering %u of %u launches, longest %u, nodes saved %u of %u (%.1f%%), span mean %.2f us max %.2f us",
					Stats.NumLaunchRuns, Stats.LaunchesInRuns, Stats.OpCounts[uint32(EOp::Launch)],
					Stats.MaxLaunchRun, Stats.NodesSavedByBatch, Stats.NumNodes,
					Stats.NumNodes ? 100.0 * double(Stats.NodesSavedByBatch) / double(Stats.NumNodes) : 0.0,
					Stats.NumLaunchRuns ? double(Stats.LaunchRunSpanTotal) / double(Stats.NumLaunchRuns) * CyclesToMicroseconds : 0.0,
					double(Stats.LaunchRunSpanMax) * CyclesToMicroseconds);
			}

			// Orphans and unreachable nodes should be zero: a writer/decoder mint divergence shifts later indices and lands edges on the wrong nodes.
			// started-not-ended is expected to be non-zero: every worker mid-task at frame close leaves its innermost node open.
			FDecodedFrame Frame;
			if (DecodeFrame(Serial - 1, Frame))
			{
				const int32 NumNodes = Frame.NumNodes();

				int32 NumOrphans = 0;
				int32 NumUnended = 0;
				TStringBuilder<256> OrphanDetail;
				for (int32 Node = 0; Node < NumNodes; ++Node)
				{
					if (Node != Frame.RootNode && Frame.GetPrerequisites(Node).IsEmpty())
					{
						++NumOrphans;

						// Local index 0 marks a dropped cross-frame edge (the thread began the frame inside an older task); anything else is a decode bug.
						if (NumOrphans <= 4)
						{
							int32 Slot = INDEX_NONE;
							for (int32 At = 0; At < Frame.ThreadBase.Num(); ++At)
							{
								if (Frame.ThreadBase[At] != INDEX_NONE && Frame.ThreadBase[At] <= Node
									&& Node < Frame.ThreadBase[At] + int32(Frame.ThreadNumNodes[At]))
								{
									Slot = At;
									break;
								}
							}
							OrphanDetail.Appendf(TEXT(" slot %d local %d of %u%s"),
								Slot,
								Slot == INDEX_NONE ? -1 : Node - Frame.ThreadBase[Slot],
								Slot == INDEX_NONE ? 0u : Frame.ThreadNumNodes[Slot],
								Frame.StartCycles[Node] ? TEXT("") : TEXT(" (never started)"));
						}
					}
					if (Frame.StartCycles[Node] != 0 && Frame.EndCycles[Node] == 0)
					{
						++NumUnended;
					}
				}

				int32 NumReachable = 0;

				// Edges from a higher node index to a lower one; the topological pass can skip its sort on a frame with none.
				int32 NumBackward = 0;
				if (Frame.RootNode != INDEX_NONE)
				{
					TArray<uint32> FwdOffsets;
					FwdOffsets.SetNumZeroed(NumNodes + 1);
					for (uint32 Source : Frame.EdgeSources)
					{
						++FwdOffsets[Source + 1];
					}
					for (int32 Node = 0; Node < NumNodes; ++Node)
					{
						FwdOffsets[Node + 1] += FwdOffsets[Node];
					}

					TArray<uint32> FwdTargets;
					FwdTargets.SetNumUninitialized(Frame.EdgeSources.Num());
					{
						TArray<uint32> Cursors = FwdOffsets;
						for (int32 To = 0; To < NumNodes; ++To)
						{
							for (uint32 From : Frame.GetPrerequisites(To))
							{
								FwdTargets[Cursors[From]++] = uint32(To);
								NumBackward += (From >= uint32(To)) ? 1 : 0;
							}
						}
					}

					TBitArray<> Seen(false, NumNodes);
					TArray<int32> Stack;
					Stack.Push(Frame.RootNode);
					Seen[Frame.RootNode] = true;
					++NumReachable;

					while (Stack.Num())
					{
						const int32 Node = Stack.Pop(EAllowShrinking::No);
						for (uint32 At = FwdOffsets[Node]; At < FwdOffsets[Node + 1]; ++At)
						{
							const uint32 Next = FwdTargets[At];
							if (!Seen[Next])
							{
								Seen[Next] = true;
								++NumReachable;
								Stack.Push(int32(Next));
							}
						}
					}
				}

				UE_LOGF(LogTaskTiming, Display,
					"  decoded: %d nodes / %d edges over %d threads, complete %d, root %d | orphans %d, unreachable %d, started-not-ended %d, backward %d, instant %u/%u |%ls",
					NumNodes, Frame.EdgeSources.Num(),
					int32(Algo::CountIf(Frame.ThreadBase, [](int32 Base) { return Base != INDEX_NONE; })),
					Frame.bComplete ? 1 : 0, Frame.RootNode,
					NumOrphans, NumNodes - NumReachable, NumUnended, NumBackward,
					Frame.OpCounts[uint32(EOp::InstantNew)], Frame.OpCounts[uint32(EOp::Instant)],
					NumOrphans ? OrphanDetail.ToString() : TEXT(" -"));

				// No stage measurement here: this frame's close token is still in flight, so ComputeStagePeriods would refuse every time.
			}
		}

		FStreamTls& Tls = FTls::Get();

		// Not via StartTaskImpl, which would emit StartExisting for the previous root handle - the one start that does not mint.
		FFrameStream& Stream = GetStream(Tls, Serial);
		EmitTimed(Stream, EOp::StartNew, FPlatformTime::Cycles64());

		GRootNode = MintNode(Tls, Stream);
		GFrameRoots[Serial % FThreadRecord::RingSize].store(GRootNode, std::memory_order_relaxed);

		Tls.TaskStack.Push(&GRootNode);
		++Tls.StackDepth;
	}

	TOptional<uint64> GetFrameCounter()
	{
		using namespace Private;

		FStreamTls& Tls = FTls::Get();
		if (Tls.StackDepth != 0)
		{
			return Tls.TaskStack.Last()->GetFrameSerial() - 1;
		}
		return {};
	}

	TOptional<uint64> GetFrameSerial()
	{
		using namespace Private;

		FStreamTls& Tls = FTls::Get();
		if (Tls.StackDepth != 0)
		{
			return Tls.TaskStack.Last()->GetFrameSerial();
		}
		return {};
	}

	FStageId RegisterStage(EStageKind Kind, const TCHAR* Name)
	{
		using namespace Private;

		if (!Name)
		{
			Name = TEXT("");
		}

		FScopeLock Lock(&GStageRegistryCS);

		const int32  Num    = GNumStages.load(std::memory_order_relaxed);
		const uint64 Serial = GFrameSerial.load(std::memory_order_relaxed);

		// Capacity - 1, so a name too long for the buffer matches its own truncation.
		auto SameName = [Name](FStageEntry const& Entry)
		{
			return FCString::Strncmp(Entry.Name, Name, FStageEntry::NameCapacity - 1) == 0;
		};

		FStageId Result = [&]()
		{
			// A live stage of the same name gets another reference: two ids for one resource would split its nodes across two stages.
			for (int32 At = 1; At < Num; ++At)
			{
				if (GStages[At].RefCount > 0 && SameName(GStages[At]))
				{
					++GStages[At].RefCount;
					return FStageId(At);
				}
			}

			// A retired slot with the same name and kind is the same resource returning, so it is revived whatever its age.
			for (int32 At = 1; At < Num; ++At)
			{
				FStageEntry& Entry = GStages[At];
				if (Entry.RefCount == 0 && Entry.Kind.load(std::memory_order_relaxed) == Kind && SameName(Entry))
				{
					Entry.RefCount  = 1;
					Entry.RetiredAt = 0;
					return FStageId(At);
				}
			}

			// Reuse the lowest retired slot whose frames have left the ring before growing, so this path runs in normal use, not only when full.
			for (int32 At = 1; At < Num; ++At)
			{
				FStageEntry& Entry = GStages[At];
				if (Entry.RefCount == 0 && (Entry.RetiredAt == 0 || Serial >= Entry.RetiredAt + FrameRingDepth))
				{
					FCString::Strncpy(Entry.Name, Name, FStageEntry::NameCapacity);
					Entry.Kind.store(Kind, std::memory_order_relaxed);
					Entry.RefCount  = 1;
					Entry.RetiredAt = 0;
					Entry.Generation.fetch_add(1, std::memory_order_release);
					return FStageId(At);
				}
			}

			if (Num >= MaxStages)
			{
				UE_LOGF(LogTaskTiming, Warning,
					"stage registry full (%d); '%ls' will not be measured", MaxStages, Name);
				return NoStage;
			}

			FStageEntry& Entry = GStages[Num];
			FCString::Strncpy(Entry.Name, Name, FStageEntry::NameCapacity);
			Entry.Kind.store(Kind, std::memory_order_relaxed);
			Entry.RefCount = 1;
			GNumStages.store(Num + 1, std::memory_order_release);
			return FStageId(Num);
		}();

		using namespace FramePacing;
		if (UE_TRACE_CHANNELEXPR_IS_ENABLED(FramePacingChannel))
		{
			UE_TRACE_LOG(FramePacing, RegisterStage, FramePacingChannel)
				<< RegisterStage.ID(Result)
				<< RegisterStage.Name(Name);
		}

		return Result;
	}

	void UnregisterStage(FStageId Stage)
	{
		using namespace Private;

		// What RegisterStage hands back when it is full, so an owner need not test for it.
		if (Stage == NoStage)
		{
			return;
		}

		FScopeLock Lock(&GStageRegistryCS);

		if (!ensureMsgf(Stage < GNumStages.load(std::memory_order_relaxed) && GStages[Stage].RefCount > 0,
			TEXT("UnregisterStage(%u): not a live stage"), uint32(Stage)))
		{
			return;
		}

	#if DO_CHECK

		// A thread keeps minting into the id it declared, so releasing it would hand those nodes to the slot's next owner.
		for (std::atomic<FThreadRecord*> const& Slot : GThreadRecords)
		{
			if (FThreadRecord const* Record = Slot.load(std::memory_order_acquire))
			{
				ensureMsgf(Record->StageId.load(std::memory_order_relaxed) != Stage,
					TEXT("UnregisterStage(%u): a thread declared this stage"), uint32(Stage));
			}
		}

	#endif

		FStageEntry& Entry = GStages[Stage];
		if (--Entry.RefCount == 0)
		{
			Entry.RetiredAt = GFrameSerial.load(std::memory_order_relaxed);
		}
	}

	void DeclareThreadStage(FStageId Stage)
	{
		using namespace Private;

		FStreamTls& Tls = FTls::Get();
		if (Tls.Record)
		{
			Tls.Record->StageId.store(Stage, std::memory_order_relaxed);
		}
	}

	FStageId DeclareThreadStage(EStageKind Kind, const TCHAR* Name)
	{
		using namespace Private;

		FStreamTls& Tls = FTls::Get();
		if (!Tls.Record)
		{
			return NoStage;
		}

		// The bound case runs every iteration, so it must not reach RegisterStage, which takes the registry lock.
		const FStageId Existing = Tls.Record->StageId.load(std::memory_order_relaxed);
		if (Existing != NoStage)
		{
			return Existing;
		}

		const FStageId Stage = RegisterStage(Kind, Name);
		Tls.Record->StageId.store(Stage, std::memory_order_relaxed);
		return Stage;
	}

	const TCHAR* GetStageName(FStageId Stage)
	{
		using namespace Private;
		return Stage != NoStage && Stage < GNumStages.load(std::memory_order_acquire)
			? GStages[Stage].Name : nullptr;
	}

	EStageKind GetStageKind(FStageId Stage)
	{
		using namespace Private;
		return Stage != NoStage && Stage < GNumStages.load(std::memory_order_acquire)
			? GStages[Stage].Kind.load(std::memory_order_relaxed) : EStageKind::Generic;
	}

	uint32 GetStageGeneration(FStageId Stage)
	{
		using namespace Private;
		return Stage != NoStage && Stage < GNumStages.load(std::memory_order_acquire)
			? GStages[Stage].Generation.load(std::memory_order_acquire) : 0;
	}

	int32 GetNumStages()
	{
		return Private::GNumStages.load(std::memory_order_acquire);
	}

	FNodeHandle CreateNode(FNodeHandle SameFrameAs, FStageId Stage)
	{
		using namespace Private;

		FStreamTls& Tls = FTls::Get();

		// Null under a wait floor mints in the waiting frame: work this thread picks up during a wait belongs to it.
		uint64 FrameSerial = SameFrameAs.GetFrameSerial();
		if (!SameFrameAs)
		{
			if (Tls.WaitFloors.IsEmpty())
			{
				return FNodeHandle();
			}
			FrameSerial = Tls.WaitFloors.Last().FrameSerial;
		}

		FFrameStream& Stream = GetStream(Tls, FrameSerial);

		// Untimed; exists so the decoder's counter advances in step - see EOp::Mint.
		uint64* P = Reserve(Stream, 1);
		P[0] = Encoding::Encode(EOp::Mint, int64(Stage));

		return MintNode(Tls, Stream);
	}

	FNodeHandle CreateNode(FNodeHandle SameFrameAs)
	{
		return CreateNode(SameFrameAs, NoStage);
	}

	void SetNodeStage(FNodeHandle Node, FStageId Stage)
	{
		using namespace Private;

		if (!Node || Stage == NoStage)
		{
			return;
		}

		FStreamTls& Tls = FTls::Get();
		FFrameStream& Stream = GetStream(Tls, Node.GetFrameSerial());

		uint64* P = Reserve(Stream, 2);
		P[0] = Encoding::Encode(EOp::SetStage, 0);
		P[1] = Encoding::PackStage(Node.GetNodeIndex(), Stage);
	}

	void SetStartTime(FNodeHandle Node, uint64 Cycles)
	{
		using namespace Private;

		if (Node)
		{
			FStreamTls& Tls = FTls::Get();
			EmitTimed(GetStream(Tls, Node.GetFrameSerial()), EOp::SetStart, Cycles, Node.GetNodeIndex());
		}
	}

	void SetEndTime(FNodeHandle Node, uint64 Cycles)
	{
		using namespace Private;

		if (Node)
		{
			FStreamTls& Tls = FTls::Get();
			EmitTimed(GetStream(Tls, Node.GetFrameSerial()), EOp::SetEnd, Cycles, Node.GetNodeIndex());
		}
	}

	void PauseNode(FNodeHandle& Node, FStageId Stage, uint64 Cycles)
	{
		using namespace Private;

		if (!Node)
		{
			return;
		}

		FStreamTls& Tls = FTls::Get();
		FFrameStream& Stream = GetStream(Tls, Node.GetFrameSerial());

		EmitTimed(Stream, EOp::PauseNode, Cycles, Encoding::PackStage(Node.GetNodeIndex(), Stage));

		Node = MintNode(Tls, Stream);
	}

	void LaunchTask(FNodeHandle& TaskNode, uint64 Cycles)
	{
		if (IsInTrackedTask())
		{
			Private::LaunchTaskImpl(TaskNode, Cycles);
		}
	}

	void StartTask(FNodeHandle& TaskNode, uint64 Cycles)
	{
		if (IsInTrackedTask() || TaskNode)
		{
			Private::StartTaskImpl(TaskNode, Cycles);
		}
	}

	void EndTask(FNodeHandle& TaskNode, uint64 Cycles)
	{
		if (TaskNode)
		{
			Private::EndTaskImpl(TaskNode, Cycles);
		}
	}

	void CompleteTask(FNodeHandle& TaskNode, uint64 Cycles)
	{
		if (IsInTrackedTask() || TaskNode)
		{
			Private::CompleteTaskImpl(TaskNode, Cycles);
		}
	}

	void PauseTask(FNodeHandle& TaskNode, uint64 Cycles)
	{
		if (TaskNode)
		{
			Private::PauseTaskImpl(TaskNode, Cycles);
		}
	}

	void SplitTask(FNodeHandle& TaskNode, uint64 Cycles)
	{
		if (TaskNode)
		{
			Private::SplitTaskImpl(TaskNode, Cycles);
		}
	}

	bool WaitForTaskBegin(uint64 Cycles)
	{
		if (IsInTrackedTask())
		{
			return Private::WaitForTaskBeginImpl(Cycles);
		}
		return false;
	}

	void WaitForTaskEnd(TConstArrayView<FNodeHandle> TasksToWaitFor, uint64 Cycles)
	{
		Private::WaitForTaskEndImpl(TasksToWaitFor, Cycles);
	}

	int32 FDecodedFrame::ResolveNodeIndex(uint32 NodeIndex) const
	{
		const uint32 Slot  = (NodeIndex >> FNodeHandle::LocalIndexBits) & (FNodeHandle::MaxThreadSlots - 1);
		const uint32 Local = NodeIndex & FNodeHandle::MaxLocalIndex;

		if (Slot >= uint32(ThreadBase.Num()) || ThreadBase[Slot] == INDEX_NONE || Local >= ThreadNumNodes[Slot])
		{
			return INDEX_NONE;
		}
		return ThreadBase[Slot] + int32(Local);
	}

	bool DecodeFrame(uint64 FrameSerial, FDecodedFrame& Out)
	{
		using namespace Private;

		Out = FDecodedFrame{};
		Out.FrameSerial = FrameSerial;

		Out.ThreadBase.Init(INDEX_NONE, FNodeHandle::MaxThreadSlots);
		Out.ThreadNumNodes.Init(0, FNodeHandle::MaxThreadSlots);

		// While this runs, a writer evicting this frame's slot retires its blocks instead of releasing them; see BindStream.
		// Only one decode is protected at a time; a concurrent second runs unprotected, which the game thread's self-check can afford.
		struct FDecodeScope
		{
			bool bOwner = false;

			explicit FDecodeScope(uint64 InFrameSerial)
			{
				uint64 Expected = NoFrameUnderDecode;
				bOwner = GFrameUnderDecode.compare_exchange_strong(Expected, InFrameSerial, std::memory_order_seq_cst);
			}

			~FDecodeScope()
			{
				if (bOwner)
				{
					GFrameUnderDecode.store(NoFrameUnderDecode, std::memory_order_seq_cst);
					ReleaseRetiredBlocks();
				}
			}
		} DecodeScope(FrameSerial);

		// Pass 1: capture each participating thread's stream and lay out the dense index space.
		// Captured values stay fixed: re-reading a still-writing thread's counters during the walk would disagree with the array bounds.
		struct FParticipant
		{
			// The newest block's extent is known only from the cursor, so it is captured alongside the list.
			FStreamBlock* Blocks     = nullptr;
			uint64 const* NewestData = nullptr;
			uint32 NewestWords       = 0;

			uint32 NumNodes = 0;
			uint32 Slot = 0;

			FStageId Stage = NoStage;
		};
		TArray<FParticipant, TInlineAllocator<64>> Participants;

		int32 NextBase = 0;
		for (uint32 Slot = 0; Slot < FNodeHandle::MaxThreadSlots; ++Slot)
		{
			FThreadRecord* Record = GThreadRecords[Slot].load(std::memory_order_acquire);
			if (Record == nullptr)
			{
				continue;
			}

			FFrameStream& Stream = Record->Ring[FrameSerial % FThreadRecord::RingSize];
			if (Stream.FrameSerial.load(std::memory_order_acquire) != FrameSerial)
			{
				continue;
			}

			FParticipant Participant;
			Participant.Blocks      = Stream.Blocks;
			Participant.NewestData  = Stream.BlockData;
			Participant.NewestWords = uint32(Stream.Cursor - Stream.BlockData);
			Participant.NumNodes    = Stream.NextLocalIndex;
			Participant.Slot        = Slot;
			Participant.Stage       = Record->StageId.load(std::memory_order_relaxed);

			const bool bPoisoned = Stream.bPoisoned;

			// Re-read the serial after the capture; paired with Detach's stores, this rules out a writer taking the slot over mid-read.
			if (Stream.FrameSerial.load(std::memory_order_seq_cst) != FrameSerial)
			{
				continue;
			}

			// A block push caught mid-way leaves a cursor extent that does not describe the newest block; drop the thread and mark the frame.
			const bool bTorn = Participant.Blocks == nullptr
				? (Participant.NumNodes != 0 || Participant.NewestWords != 0)
				: (Participant.NewestData != Participant.Blocks->Data || Participant.NewestWords > FStreamBlock::NumDataWords);
			if (bTorn)
			{
				Out.bComplete = false;
				continue;
			}

			// Its index space overflowed, so nothing in the frame can be trusted; stop before sizing 2^21 nodes of arrays for it.
			if (bPoisoned)
			{
				Out.bComplete = false;
				return false;
			}

			Out.ThreadBase[Slot]     = NextBase;
			Out.ThreadNumNodes[Slot] = Participant.NumNodes;
			NextBase += int32(Participant.NumNodes);

			Participants.Add(Participant);
		}

		// Once the frame RingSize newer is open, threads are taking this frame's slots over, the game thread's root included.
		// The serial check above cannot tell a taken-over stream from one that never touched the frame, so the rest would name nodes that are gone.
		// Read after the captures: any takeover they saw happened after the store that opened the newer frame.
		if (GFrameSerial.load(std::memory_order_seq_cst) >= FrameSerial + FThreadRecord::RingSize)
		{
			Out.bComplete = false;
			return false;
		}

		if (Participants.IsEmpty())
		{
			return false;
		}

		Out.StartCycles.SetNumZeroed(NextBase);
		Out.EndCycles.SetNumZeroed(NextBase);

		// Every node starts out on its minting thread's stage; explicit stages in the records override it below.
		Out.NodeStage.SetNumUninitialized(NextBase);
		for (FParticipant const& Participant : Participants)
		{
			const int32 Base = Out.ThreadBase[Participant.Slot];
			for (uint32 At = 0; At < Participant.NumNodes; ++At)
			{
				Out.NodeStage[Base + int32(At)] = Participant.Stage;
			}
		}

		struct FRawEdge
		{
			int32 To;
			int32 From;
			EOp   Op;
		};
		TArray<FRawEdge> RawEdges;

		// Nodes with an explicit stage, which must survive AttributeToRunner when the task starts.
		TBitArray<> StageExplicit(false, NextBase);
		RawEdges.Reserve(NextBase * 2);

		// Pass 2: replay each thread's records, mirroring the writer's state machine exactly.
		for (FParticipant const& Participant : Participants)
		{
			// Walk oldest-first: deltas only compose in write order.
			TArray<FStreamBlock*, TInlineAllocator<32>> Ordered;
			for (FStreamBlock* Block = Participant.Blocks; Block != nullptr; Block = Block->Next)
			{
				Ordered.Add(Block);
			}
			Algo::Reverse(Ordered);

			uint64 const* NewestData = Participant.NewestData;
			uint32 const  NewestWords = Participant.NewestWords;

			// PreviousNode is the last node this thread finished in this frame; replay reproduces it, so the stream does not carry it.
			uint32 NextLocalIndex = 0;
			int32  PreviousNode   = INDEX_NONE;
			uint64 Timestamp      = 0;

			// Tags the edges the current op creates; at a block boundary it is instead the last record replayed before the resync check.
			EOp    CurrentOp      = EOp::Num;

			TArray<int32, TInlineAllocator<32>> TaskStack;
			TArray<int32, TInlineAllocator<8>>  WaitFloors;

			// Mirrors FStreamTls::StackDepth, measured from the current wait floor; every emptiness test below must use this, not TaskStack.Num().
			auto Depth = [&TaskStack, &WaitFloors]() -> int32
			{
				return TaskStack.Num() - (WaitFloors.Num() ? WaitFloors.Last() : 0);
			};

			auto Mint = [&]() -> int32
			{
				if (NextLocalIndex >= Participant.NumNodes)
				{
					// Past the counter pass 1 sampled: the rest of this thread's stream cannot be placed.
					return INDEX_NONE;
				}
				return Out.ThreadBase[Participant.Slot] + int32(NextLocalIndex++);
			};

			// A task belongs to the stage that ran it: LaunchTask mints on the launching thread, so attribution waits for the start.
			// Continuations keep the minting thread's stage from the pass-1 fill, since that is the thread they run on.
			auto AttributeToRunner = [&Out, &StageExplicit, &Participant](int32 Node)
			{
				if (!StageExplicit[Node])
				{
					Out.NodeStage[Node] = Participant.Stage;
				}
			};

			// An explicit stage belongs to the work, so it carries across the continuations that work mints as it runs.
			// Propagating during replay only sees stamps recorded earlier in the same thread's stream, which is the obligation SetNodeStage carries.
			auto InheritStage = [&Out, &StageExplicit](int32 Continuation, int32 From)
			{
				if (Continuation != INDEX_NONE && From != INDEX_NONE && StageExplicit[From])
				{
					Out.NodeStage[Continuation] = Out.NodeStage[From];
					StageExplicit[Continuation] = true;
				}
			};

			auto AddEdge = [&RawEdges, &CurrentOp](int32 To, int32 From)
			{
				if (To != INDEX_NONE && From != INDEX_NONE)
				{
					RawEdges.Add(FRawEdge{ To, From, CurrentOp });
				}
			};

			// Nothing legitimately starts twice, so a start on a started node means the index named the wrong node.
			auto NoteRestart = [&Out, &Participant, &Depth](int32 New, uint64 Payload, uint64 Timestamp)
			{
				if (New != INDEX_NONE && Out.StartCycles[New] != 0 && Out.RestartNode == INDEX_NONE)
				{
					const uint32 Named = uint32(Payload) & uint32(FNodeHandle::NodeIndexMask);

					Out.RestartNode      = New;
					Out.RestartSlot      = int32(Participant.Slot);
					Out.RestartNodeSlot  = (Named >> FNodeHandle::LocalIndexBits) & (FNodeHandle::MaxThreadSlots - 1);
					Out.RestartNodeLocal = Named & FNodeHandle::MaxLocalIndex;
					Out.RestartDepth     = Depth();
					Out.RestartWasStart  = Out.StartCycles[New];
					Out.RestartNowStart  = Timestamp;
				}
			};

			bool bStop = false;

			for (int32 Index = 0; Index < Ordered.Num() && !bStop; ++Index)
			{
				FStreamBlock* Block = Ordered[Index];
				const bool bIsNewest = (Index == Ordered.Num() - 1);
				const uint64* Data = bIsNewest ? NewestData : Block->Data;
				const uint32 Words = bIsNewest ? NewestWords : Block->NumUsedWords;

				for (uint32 Word = 0; Word < Words; )
				{
					const uint64 W = Data[Word];
					const EOp Op = Encoding::DecodeOp(W);
					if (uint32(Op) >= uint32(EOp::Num))
					{
						Out.bComplete = false;
						bStop = true;
						break;
					}

					const uint32 RecordWords = Encoding::NumWords[uint32(Op)];
					if (Word + RecordWords > Words)
					{
						break;
					}

					const uint64 Payload = (RecordWords == 2) ? Data[Word + 1] : 0;
					Word += RecordWords;

					if (Op == EOp::SyncAbsolute)
					{
						Timestamp = Payload;

						// The writer's node counter at this point: the only direct check that the replay has not diverged from the writer.
						const uint32 WriterIndex = uint32(W >> Encoding::OpcodeBits);
						if (WriterIndex != NextLocalIndex)
						{
							// Keep the first: it brackets the record responsible, and later boundaries inherit the same difference.
							if (Out.DesyncSlot == INDEX_NONE)
							{
								Out.DesyncSlot         = int32(Participant.Slot);
								Out.DesyncWriterIndex  = WriterIndex;
								Out.DesyncDecoderIndex = NextLocalIndex;
								Out.DesyncLastOp       = CurrentOp;
							}

							// Trust the writer from here, since its indices are the ones the records name; nodes between the two counts stay untimed.
							NextLocalIndex = FMath::Min(WriterIndex, Participant.NumNodes);
							Out.bComplete  = false;
						}
						continue;
					}
					CurrentOp = Op;
					++Out.OpCounts[uint32(Op)];

					// Prereq, Mint and SetStage are untimed; Mint and SetStage put other things in the delta field.
					if (Op != EOp::Prereq && Op != EOp::Mint && Op != EOp::SetStage)
					{
						Timestamp = uint64(int64(Timestamp) + Encoding::DecodeDelta(W));
					}

					switch (Op)
					{
					case EOp::Mint:
					{
						const int32 New = Mint();

						// Zero means "whatever this thread declared", which the pass-1 fill already applied.
						const int64 Stage = Encoding::DecodeDelta(W);
						if (New != INDEX_NONE && Stage != 0)
						{
							Out.NodeStage[New] = FStageId(Stage);
							StageExplicit[New] = true;
						}
						break;
					}

					case EOp::StartNew:
					{
						// Depth zero is the frame root, which has no inbound edge by design.
						const int32 Current = Depth() ? TaskStack.Last() : INDEX_NONE;
						if (Current != INDEX_NONE)
						{
							Out.EndCycles[Current] = Timestamp;
							PreviousNode = Current;
						}

						const int32 New = Mint();
						AddEdge(New, Current);
						if (New != INDEX_NONE)
						{
							Out.StartCycles[New] = Timestamp;
							AttributeToRunner(New);
						}
						TaskStack.Push(New);
						break;
					}

					case EOp::StartExisting:
					{
						const int32 New = Out.ResolveNodeIndex(uint32(Payload) & FNodeHandle::NodeIndexMask);
						NoteRestart(New, Payload, Timestamp);

						if (Depth())
						{
							const int32 Current = TaskStack.Last();
							if (Current != INDEX_NONE)
							{
								Out.EndCycles[Current] = Timestamp;
							}
							PreviousNode = Current;

							AddEdge(New, Current);
						}
						else
						{
							// A free thread picking up launched work: link to what it last finished, keeping the graph connected along the thread.
							AddEdge(New, PreviousNode);
						}

						if (New != INDEX_NONE)
						{
							Out.StartCycles[New] = Timestamp;
							AttributeToRunner(New);
						}
						TaskStack.Push(New);
						break;
					}

					case EOp::EndTop:
					{
						if (Depth() == 0)
						{
							Out.bComplete = false;
							break;
						}

						const int32 Ending = TaskStack.Pop(EAllowShrinking::No);
						if (Ending != INDEX_NONE)
						{
							Out.EndCycles[Ending] = Timestamp;
						}
						PreviousNode = Ending;

						if (Depth())
						{
							const int32 Parent = Mint();
							AddEdge(Parent, Ending);
							InheritStage(Parent, TaskStack.Last());
							if (Parent != INDEX_NONE)
							{
								Out.StartCycles[Parent] = Timestamp;
							}
							TaskStack.Last() = Parent;
						}
						break;
					}

					case EOp::Instant:
					{
						const int32 New = Out.ResolveNodeIndex(uint32(Payload) & FNodeHandle::NodeIndexMask);
						NoteRestart(New, Payload, Timestamp);

						if (Depth())
						{
							// Nested: StartExisting's split and EndTop's resume in one record.
							const int32 Current = TaskStack.Last();
							if (Current != INDEX_NONE)
							{
								Out.EndCycles[Current] = Timestamp;
							}
							AddEdge(New, Current);

							const int32 Continuation = Mint();
							AddEdge(Continuation, New);
							InheritStage(Continuation, Current);
							if (Continuation != INDEX_NONE)
							{
								Out.StartCycles[Continuation] = Timestamp;
							}
							TaskStack.Last() = Continuation;
						}
						else
						{
							// A free thread closing launched work: thread adjacency, as StartExisting.
							AddEdge(New, PreviousNode);
						}

						if (New != INDEX_NONE)
						{
							Out.StartCycles[New] = Timestamp;
							Out.EndCycles[New]   = Timestamp;
							AttributeToRunner(New);
						}
						PreviousNode = New;
						break;
					}

					case EOp::InstantNew:
					{
						// Depth zero means the stream has diverged; mint both nodes regardless so the next resync pinpoints where it began.
						const int32 Current = Depth() ? TaskStack.Last() : INDEX_NONE;
						if (Depth() == 0)
						{
							Out.bComplete = false;
						}
						if (Current != INDEX_NONE)
						{
							Out.EndCycles[Current] = Timestamp;
						}

						const int32 New = Mint();
						AddEdge(New, Current);
						if (New != INDEX_NONE)
						{
							Out.StartCycles[New] = Timestamp;
							Out.EndCycles[New]   = Timestamp;
							AttributeToRunner(New);
						}
						PreviousNode = New;

						const int32 Continuation = Mint();
						AddEdge(Continuation, New);
						InheritStage(Continuation, Current);
						if (Continuation != INDEX_NONE)
						{
							Out.StartCycles[Continuation] = Timestamp;
						}
						if (Depth())
						{
							TaskStack.Last() = Continuation;
						}
						break;
					}

					case EOp::Launch:
					{
						const int32 Current = Depth() ? TaskStack.Last() : INDEX_NONE;
						if (Current != INDEX_NONE)
						{
							Out.EndCycles[Current] = Timestamp;
						}
						PreviousNode = Current;

						const int32 Task = Mint();
						AddEdge(Task, Current);

						const int32 Continuation = Mint();
						AddEdge(Continuation, Current);
						InheritStage(Continuation, Current);
						if (Continuation != INDEX_NONE)
						{
							Out.StartCycles[Continuation] = Timestamp;
						}

						if (Depth())
						{
							TaskStack.Last() = Continuation;
						}
						break;
					}

					case EOp::Pause:
					{
						if (Depth() == 0)
						{
							Out.bComplete = false;
							break;
						}

						const int32 Paused = TaskStack.Pop(EAllowShrinking::No);
						if (Paused != INDEX_NONE)
						{
							Out.EndCycles[Paused] = Timestamp;
						}
						PreviousNode = Paused;

						// No start time: the continuation does not begin until the task is resumed.
						const int32 Continuation = Mint();
						AddEdge(Continuation, Paused);
						InheritStage(Continuation, Paused);
						break;
					}

					case EOp::Split:
					{
						const int32 Subject = Out.ResolveNodeIndex(uint32(Payload) & FNodeHandle::NodeIndexMask);

						const int32 New = Mint();
						AddEdge(New, Subject);
						InheritStage(New, Subject);
						if (New != INDEX_NONE)
						{
							Out.StartCycles[New] = Timestamp;
							Out.EndCycles[New]   = Timestamp;
						}

						// A subject still on this thread's stack moved with the split: the writer's stack points at the handle Split rewrote.
						// Searched past wait floors, since a floor hides entries from the entry points, not from a handle rewrite.
						if (Subject != INDEX_NONE)
						{
							for (int32 At = TaskStack.Num() - 1; At >= 0; --At)
							{
								if (TaskStack[At] == Subject)
								{
									// Still running, so this is where it stops; a subject Close() split had already ended.
									Out.EndCycles[Subject] = Timestamp;
									TaskStack[At] = New;
									break;
								}
							}
						}
						break;
					}

					case EOp::PauseNode:
					{
						const int32 Paused = Out.ResolveNodeIndex(Encoding::UnpackStageNode(Payload));
						if (Paused != INDEX_NONE)
						{
							Out.EndCycles[Paused] = Timestamp;
						}

						// As Pause: no start time until ResumeNode, so the gap reads as slack.
						const int32 Continuation = Mint();
						AddEdge(Continuation, Paused);

						// Stamped from the record, not inherited: the subject was stamped in another thread's stream, which replay may not have reached yet.
						if (Continuation != INDEX_NONE)
						{
							Out.NodeStage[Continuation] = Encoding::UnpackStageId(Payload);
							StageExplicit[Continuation] = true;
						}

						// Neither the stack nor PreviousNode is touched: the writer pushed nothing, and the subject never ran on this thread.
						break;
					}

					case EOp::WaitBegin:
					{
						if (Depth() == 0)
						{
							Out.bComplete = false;
							break;
						}

						const int32 Current = TaskStack.Last();
						if (Current != INDEX_NONE)
						{
							Out.EndCycles[Current] = Timestamp;
						}
						PreviousNode = Current;

						// Mirrors PushWaitFloor, so the depths agree record for record.
						WaitFloors.Push(TaskStack.Num());
						break;
					}

					case EOp::WaitEnd:
					{
						if (WaitFloors.IsEmpty())
						{
							Out.bComplete = false;
							break;
						}

						// Mirrors PopWaitFloor: anything left unfinished during the wait is dropped.
						const int32 Floor = WaitFloors.Pop(EAllowShrinking::No);
						TaskStack.SetNum(Floor, EAllowShrinking::No);

						if (TaskStack.IsEmpty())
						{
							Out.bComplete = false;
							break;
						}

						const int32 Current = TaskStack.Last();
						const int32 Continuation = Mint();

						// PreviousNode may be a task run during the wait, so a second edge back to the waiting node keeps them joined.
						AddEdge(Continuation, PreviousNode);
						if (PreviousNode != Current)
						{
							AddEdge(Continuation, Current);
						}

						InheritStage(Continuation, Current);

						if (Continuation != INDEX_NONE)
						{
							Out.StartCycles[Continuation] = Timestamp;
						}
						TaskStack.Last() = Continuation;
						break;
					}

					case EOp::SetStage:
					{
						const int32 Node = Out.ResolveNodeIndex(Encoding::UnpackStageNode(Payload));
						if (Node != INDEX_NONE)
						{
							Out.NodeStage[Node] = Encoding::UnpackStageId(Payload);
							StageExplicit[Node] = true;
						}
						break;
					}

					case EOp::Prereq:
					{
						AddEdge(
							Out.ResolveNodeIndex(Encoding::UnpackPrereqTarget(Payload)),
							Out.ResolveNodeIndex(Encoding::UnpackPrereqSource(Payload)));
						break;
					}

					case EOp::SetStart:
					{
						const int32 Node = Out.ResolveNodeIndex(uint32(Payload) & FNodeHandle::NodeIndexMask);
						if (Node != INDEX_NONE)
						{
							Out.StartCycles[Node] = Timestamp;
						}
						break;
					}

					case EOp::SetEnd:
					{
						const int32 Node = Out.ResolveNodeIndex(uint32(Payload) & FNodeHandle::NodeIndexMask);
						if (Node != INDEX_NONE)
						{
							Out.EndCycles[Node] = Timestamp;
						}
						break;
					}

					default:
						break;
					}
				}
			}
		}

		// Pass 3: counting sort the edges into CSR.
		Out.EdgeOffsets.SetNumZeroed(NextBase + 1);
		for (FRawEdge const& Edge : RawEdges)
		{
			++Out.EdgeOffsets[Edge.To + 1];
		}
		for (int32 Node = 0; Node < NextBase; ++Node)
		{
			Out.EdgeOffsets[Node + 1] += Out.EdgeOffsets[Node];
		}

		Out.EdgeSources.SetNumUninitialized(RawEdges.Num());
		Out.EdgeOp.SetNumUninitialized(RawEdges.Num());

		TArray<uint32> Cursors = Out.EdgeOffsets;
		for (FRawEdge const& Edge : RawEdges)
		{
			const uint32 At = Cursors[Edge.To]++;
			Out.EdgeSources[At] = uint32(Edge.From);
			Out.EdgeOp[At] = uint8(Edge.Op);
		}

		// Resolve rejects another frame's serial, so a stale ring slot needs no separate test.
		Out.RootNode = Out.Resolve(GFrameRoots[FrameSerial % FThreadRecord::RingSize].load(std::memory_order_relaxed));
		return true;
	}

	namespace Private
	{
		// Held thread_local by its users so the arrays keep their capacity across frames.
		struct FPathScratch
		{
			// Built once per frame and shared by every query.
			TArray<uint32> ChildOffsets;   // CSR of outgoing edges, NumNodes + 1
			TArray<uint32> ChildData;      // ranks, not node indices
			TArray<uint32> Cursors;
			TArray<uint32> Remaining;      // unsatisfied prerequisites, counted down by Kahn
			TArray<int32>  TopoOrder;      // NumNodes + 1: the sort writes a node before it is committed
			TArray<int32>  Rank;           // inverse of TopoOrder

			// Gathered into rank order so a query's sweep over its contiguous rank window reads sequentially.
			TArray<uint32> ChildRange;     // two per rank: the node's CSR range, begin then end
			TArray<uint64> StartByRank;
			TArray<uint64> EndByRank;
			int32 NumNodes = 0;
			bool  bAcyclic = false;

			// Per-query state, indexed by rank.
			// Distance is Unreachable between queries: each query restores its own window, which avoids a whole-frame fill per call.
			TArray<int64>  Distance;
			TArray<int64>  WorkTo;         // work along the winning path, up to but excluding the node
			TArray<int32>  Predecessor;    // a rank, not a node index

			// WorkTo and Predecessor need no clearing: both are read only where this query set Distance.
		};

		static constexpr int64 Unreachable = TNumericLimits<int64>::Max();

		// A missing start or end reads as 0, which as a duration would add an absolute clock reading to the total.
		static inline uint64 NodeDuration(uint64 const* StartCycles, uint64 const* EndCycles, int32 Node)
		{
			const uint64 Start = StartCycles[Node];
			const uint64 End   = EndCycles[Node];
			return (Start && End && End >= Start) ? End - Start : 0;
		}

		// The endpoint-independent half of a walk, built once per frame and shared by every query in ComputeStagePeriods.
		static void BuildFrameTopology(FDecodedFrame const& Frame, FPathScratch& Scratch)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(TaskTiming_BuildFrameTopology);

			const int32 NumNodes = Frame.NumNodes();
			const int32 NumEdges = Frame.EdgeSources.Num();

			Scratch.NumNodes = NumNodes;
			Scratch.bAcyclic = false;

			if (NumNodes == 0)
			{
				return;
			}

			// Raw pointers rather than TArray::operator[]: the checked-build range check was a measurable share of the pacer's frame.
			uint32 const* const EdgeOffsets = Frame.EdgeOffsets.GetData();
			uint32 const* const EdgeSources = Frame.EdgeSources.GetData();

			// Invert the prerequisite CSR: relaxation needs outgoing edges.
			Scratch.ChildOffsets.Reset();
			Scratch.ChildOffsets.SetNumZeroed(NumNodes + 1);
			uint32* const ChildOffsets = Scratch.ChildOffsets.GetData();

			for (int32 At = 0; At < NumEdges; ++At)
			{
				++ChildOffsets[EdgeSources[At] + 1];
			}

			Scratch.Remaining.SetNumUninitialized(NumNodes, EAllowShrinking::No);
			Scratch.TopoOrder.SetNumUninitialized(NumNodes + 1, EAllowShrinking::No);
			uint32* const Remaining = Scratch.Remaining.GetData();
			int32*  const TopoOrder = Scratch.TopoOrder.GetData();
			int32 NumOrdered = 0;

			for (int32 Node = 0; Node < NumNodes; ++Node)
			{
				ChildOffsets[Node + 1] += ChildOffsets[Node];

				const uint32 NumPrereqs = EdgeOffsets[Node + 1] - EdgeOffsets[Node];
				Remaining[Node] = NumPrereqs;
				if (NumPrereqs == 0)
				{
					TopoOrder[NumOrdered++] = Node;
				}
			}

			Scratch.ChildData.SetNumUninitialized(NumEdges, EAllowShrinking::No);
			Scratch.Cursors = Scratch.ChildOffsets;
			uint32* const ChildData = Scratch.ChildData.GetData();
			uint32* const Cursors   = Scratch.Cursors.GetData();

			for (int32 Node = 0; Node < NumNodes; ++Node)
			{
				// Hoisted: the uint32 stores below may alias the offsets, so the compiler would otherwise reload the bound per edge.
				const uint32 EdgeEnd = EdgeOffsets[Node + 1];

				for (uint32 At = EdgeOffsets[Node]; At < EdgeEnd; ++At)
				{
					ChildData[Cursors[EdgeSources[At]]++] = uint32(Node);
				}
			}

			// Kahn over the whole frame rather than a DFS from a sink: one linear pass that every query shares.
			for (int32 At = 0; At < NumOrdered; ++At)
			{
				const int32 Node = TopoOrder[At];
				const uint32 ChildEnd = ChildOffsets[Node + 1];

				for (uint32 Slot = ChildOffsets[Node]; Slot < ChildEnd; ++Slot)
				{
					const uint32 Child = ChildData[Slot];

					// Branchless: always write, keep only if the count reached zero; the store is cheaper than the unpredictable branch.
					// TopoOrder has one spare slot for the write past the last node.
					TopoOrder[NumOrdered] = int32(Child);
					NumOrdered += int32(--Remaining[Child] == 0);
				}
			}

			// A cycle leaves nodes blocked; a correct writer cannot produce one, so this is a decode bug.
			if (NumOrdered != NumNodes)
			{
				return;
			}

			// Rank bounds a query to its span: edges run from lower rank to higher, so a Start -> Sink path lies between their ranks.
			// Fused with the rank-order gather, so every later sweep reads its window in address order.
			Scratch.Rank.SetNumUninitialized(NumNodes, EAllowShrinking::No);
			Scratch.ChildRange.SetNumUninitialized(2 * NumNodes, EAllowShrinking::No);
			Scratch.StartByRank.SetNumUninitialized(NumNodes, EAllowShrinking::No);
			Scratch.EndByRank.SetNumUninitialized(NumNodes, EAllowShrinking::No);

			int32*  const Rank        = Scratch.Rank.GetData();
			uint32* const ChildRange  = Scratch.ChildRange.GetData();
			uint64* const StartByRank = Scratch.StartByRank.GetData();
			uint64* const EndByRank   = Scratch.EndByRank.GetData();
			uint64 const* const StartCycles = Frame.StartCycles.GetData();
			uint64 const* const EndCycles   = Frame.EndCycles.GetData();

			for (int32 At = 0; At < NumNodes; ++At)
			{
				const int32 Node = TopoOrder[At];

				Rank[Node] = At;
				ChildRange[2 * At]     = ChildOffsets[Node];
				ChildRange[2 * At + 1] = ChildOffsets[Node + 1];
				StartByRank[At] = StartCycles[Node];
				EndByRank[At]   = EndCycles[Node];
			}

			// Edges name ranks from here on: one random read per edge per frame instead of per sweep.
			for (int32 At = 0; At < NumEdges; ++At)
			{
				ChildData[At] = uint32(Rank[ChildData[At]]);
			}

			// Grow-only, filling just the new tail: the rest already holds Unreachable because every query restores its window.
			const int32 Grown = NumNodes - Scratch.Distance.Num();
			if (Grown > 0)
			{
				Scratch.Distance.AddUninitialized(Grown);

				int64* const Distance = Scratch.Distance.GetData();
				for (int32 Node = NumNodes - Grown; Node < NumNodes; ++Node)
				{
					Distance[Node] = Unreachable;
				}
			}

			if (Scratch.WorkTo.Num() < NumNodes)
			{
				Scratch.WorkTo.SetNumUninitialized(NumNodes, EAllowShrinking::No);
			}
			if (Scratch.Predecessor.Num() < NumNodes)
			{
				Scratch.Predecessor.SetNumUninitialized(NumNodes, EAllowShrinking::No);
			}

			Scratch.bAcyclic = true;
		}

		// Relaxes Start -> Sink over a built topology, minimising accumulated slack, and reports the work along the winning path.
		// bWantPath is a template parameter so path-less queries also skip the Predecessor store on every improving edge.
		template <bool bWantPath>
		static bool WalkFramePath(FDecodedFrame const& Frame, FPathScratch& Scratch, int32 StartNode, int32 SinkNode, FCriticalPath& Out)
		{
			Out.Slack = 0;
			Out.Work  = 0;
			Out.Path.Reset();

			const int32 NumNodes = Scratch.NumNodes;
			const int32 RootNode = (StartNode == INDEX_NONE) ? Frame.RootNode : StartNode;

			if (NumNodes == 0 || RootNode == INDEX_NONE || RootNode >= NumNodes)
			{
				Out.Result = ECriticalPathResult::NoRoot;
				return false;
			}

			if (SinkNode == INDEX_NONE || SinkNode >= NumNodes)
			{
				Out.Result = ECriticalPathResult::NoSink;
				return false;
			}

			if (!Scratch.bAcyclic)
			{
				Out.Result = ECriticalPathResult::Cycle;
				return false;
			}

			// Raw pointers for the same reason as in BuildFrameTopology.
			uint32 const* const ChildRange  = Scratch.ChildRange.GetData();
			uint32 const* const ChildData   = Scratch.ChildData.GetData();
			uint64 const* const StartByRank = Scratch.StartByRank.GetData();
			uint64 const* const EndByRank   = Scratch.EndByRank.GetData();
			int32  const* const Rank        = Scratch.Rank.GetData();
			int64* const        Distance    = Scratch.Distance.GetData();
			int64* const        WorkTo      = Scratch.WorkTo.GetData();
			int32* const        Predecessor = Scratch.Predecessor.GetData();

			// Start ranked after the sink: no chain can join them, so skip the sweep.
			const int32 StartRank = Rank[RootNode];
			const int32 SinkRank  = Rank[SinkNode];
			if (SinkRank < StartRank)
			{
				Out.Result = ECriticalPathResult::Unreachable;
				return false;
			}

			Distance[StartRank] = 0;
			WorkTo[StartRank]   = 0;
			if constexpr (bWantPath)
			{
				Predecessor[StartRank] = INDEX_NONE;
			}

			// Equal ranks mean Start == Sink; the seeding above is then the whole answer.
			for (int32 At = StartRank; At < SinkRank; ++At)
			{
				const int64 CurrentDistance = Distance[At];
				if (CurrentDistance == Unreachable)
				{
					continue;
				}

				const uint64 CurrentEnd = EndByRank[At];

				// Final by now: every edge into this node comes from a lower rank, so nothing can still change its WorkTo.
				const int64 CurrentWork = WorkTo[At] + int64(NodeDuration(StartByRank, EndByRank, At));

				// Read once, for the reason given on the same loop in BuildFrameTopology.
				const uint32 ChildEnd = ChildRange[2 * At + 1];

				for (uint32 Slot = ChildRange[2 * At]; Slot < ChildEnd; ++Slot)
				{
					const int32 Child = int32(ChildData[Slot]);

					// Ranked past the sink, so it cannot lead back; skipping it also keeps writes inside the window the query restores.
					if (Child > SinkRank)
					{
						continue;
					}

					// Clamped: a missing start reads as 0, which would make the gap hugely negative and win every comparison.
					const int64 Gap = int64(StartByRank[Child]) - int64(CurrentEnd);
					const int64 NewDistance = CurrentDistance + FMath::Max<int64>(Gap, 0);

					// Unreachable is the largest int64, so a first visit always improves.
					int64& ChildDistance = Distance[Child];
					if (NewDistance >= ChildDistance)
					{
						continue;
					}

					ChildDistance = NewDistance;
					WorkTo[Child] = CurrentWork;
					if constexpr (bWantPath)
					{
						Predecessor[Child] = At;
					}
				}
			}

			const bool bReached = Distance[SinkRank] != Unreachable;
			if (bReached)
			{
				Out.Slack = uint64(Distance[SinkRank]);

				// WorkTo excludes its own node, so add the sink's duration; both endpoints count.
				Out.Work = uint64(WorkTo[SinkRank]) + NodeDuration(StartByRank, EndByRank, SinkRank);

				if constexpr (bWantPath)
				{
					// The chain is in ranks; the path is reported in node indices.
					int32 const* const TopoOrder = Scratch.TopoOrder.GetData();
					for (int32 At = SinkRank; At != INDEX_NONE; At = Predecessor[At])
					{
						Out.Path.Add(TopoOrder[At]);
						if (At == StartRank)
						{
							break;
						}
					}
					Algo::Reverse(Out.Path);
				}

				Out.Result = ECriticalPathResult::Walked;
			}
			else
			{
				Out.Result = ECriticalPathResult::Unreachable;
			}

			// Restore only the window, the only part of Distance this query assigned.
			for (int32 At = StartRank; At <= SinkRank; ++At)
			{
				Distance[At] = Unreachable;
			}

			return bReached;
		}
	}

	void EmitFramePacingTrace(FDecodedFrame const& DecodedFrame, FCriticalPath const& CriticalPath)
	{
		using namespace FramePacing;
		if (!UE_TRACE_CHANNELEXPR_IS_ENABLED(FramePacingChannel))
		{
			return;
		}

		// UE_TRACE_LOG declares a local named after the event, so `Frame` below is the event, not a decoded frame.
		const uint64 FrameNumber = DecodedFrame.FrameSerial - 1;

		UE_TRACE_LOG(FramePacing, Frame, FramePacingChannel)
			<< Frame.FrameNumber(FrameNumber);

		uint64 PrevEnd = 0;
		for (int32 Node : CriticalPath.Path)
		{
			const uint64 Start = DecodedFrame.StartCycles[Node];
			if (Start == 0)
			{
				// No start record: nothing to draw, and nothing for the next gap to measure from.
				continue;
			}

			// An unfinished node reads End as 0; collapse to the start rather than draw a span back to the epoch.
			const uint64 End = DecodedFrame.EndCycles[Node];
			const uint64 DrawnEnd = (End >= Start) ? End : Start;

			// Two nodes on the path can overlap, which leaves no gap to draw.
			if (PrevEnd != 0 && Start > PrevEnd)
			{
				UE_TRACE_LOG(FramePacing, Event, FramePacingChannel)
					<< Event.StartTimestamp(PrevEnd)
					<< Event.EndTimestamp(Start)
					<< Event.StageID(0)
					<< Event.IsSlack(true);
			}

			UE_TRACE_LOG(FramePacing, Event, FramePacingChannel)
				<< Event.StartTimestamp(Start)
				<< Event.EndTimestamp(DrawnEnd)
				<< Event.StageID(DecodedFrame.NodeStage[Node])
				<< Event.IsSlack(false);

			PrevEnd = DrawnEnd;
		}
	}

	bool ComputeCriticalPath(FDecodedFrame const& Frame, int32 SinkNode, FCriticalPath& Out, int32 StartNode)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(TaskTiming_ComputeCriticalPath);

		using namespace Private;

		// Separate from ComputeStagePeriods' scratch: its self-check calls this mid-walk, and sharing would rebuild the topology underneath it.
		static thread_local FPathScratch Scratch;

		BuildFrameTopology(Frame, Scratch);
		return WalkFramePath</*bWantPath*/ true>(Frame, Scratch, StartNode, SinkNode, Out);
	}

	bool SplitPathAtStage(FDecodedFrame const& Frame, FCriticalPath const& Path, FStageId Stage, FPathSplit& Out)
	{
		Out = FPathSplit();

		if (Stage == NoStage)
		{
			return false;
		}

		// Search backwards for the latest stage node: an earlier anchor would double-count stage work after it, which the period already covers.
		int32 AnchorAt = INDEX_NONE;
		for (int32 At = Path.Path.Num() - 1; At >= 0; --At)
		{
			if (Frame.NodeStage[Path.Path[At]] == Stage)
			{
				AnchorAt = At;
				break;
			}
		}

		if (AnchorAt == INDEX_NONE)
		{
			return false;
		}

		// Same conventions as WalkFramePath: the caller computes Path.Slack - LeadSlack, so any difference shows up as a false residual.
		for (int32 At = 0; At < AnchorAt; ++At)
		{
			const uint64 Start = Frame.StartCycles[Path.Path[At]];
			const uint64 End   = Frame.EndCycles[Path.Path[At]];

			if (Start && End && End >= Start)
			{
				Out.LeadWork += End - Start;
			}

			const int64 Gap = int64(Frame.StartCycles[Path.Path[At + 1]]) - int64(End);
			Out.LeadSlack += uint64(FMath::Max<int64>(Gap, 0));
		}

		Out.Anchor = Path.Path[AnchorAt];
		return true;
	}

	bool ComputeStagePeriods(FDecodedFrame const& Frame, FStagePeriods& Out)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(TaskTiming_ComputeStagePeriods);

		using namespace Private;

		Out.Stages.Reset();
		Out.Slowest = INDEX_NONE;
		Out.Period = 0;
		Out.NumChainBroken = 0;
		Out.FrameSink = INDEX_NONE;

		// Field by field so FramePath.Path keeps its capacity across frames.
		Out.FramePath.Slack  = 0;
		Out.FramePath.Work   = 0;
		Out.FramePath.Result = ECriticalPathResult::Unreachable;
		Out.FramePath.Path.Reset();

		const int32 NumNodes  = Frame.NumNodes();
		const int32 NumStages = GetNumStages();
		if (NumNodes == 0 || NumStages <= 1 || Frame.NodeStage.Num() != NumNodes)
		{
			return false;
		}

		// Pass 1: each stage's extent, by timestamp rather than node index since a stage's nodes can come from several threads.
		struct FAccum
		{
			int32  First      = INDEX_NONE;
			int32  Last       = INDEX_NONE;
			int32  Num        = 0;
			uint64 FirstStart = 0;
			uint64 LastEnd    = 0;
			uint64 Occupancy  = 0;
		};

		TArray<FAccum, TInlineAllocator<16>> Accum;
		Accum.SetNum(NumStages);

		for (int32 Node = 0; Node < NumNodes; ++Node)
		{
			const FStageId Stage = Frame.NodeStage[Node];
			if (Stage == NoStage || int32(Stage) >= NumStages)
			{
				continue;
			}

			const uint64 Start = Frame.StartCycles[Node];
			const uint64 End   = Frame.EndCycles[Node];

			FAccum& A = Accum[Stage];
			++A.Num;

			// Unstarted nodes cannot begin the extent nor unended ones end it; the resulting under-read is the safe direction.
			if (Start != 0 && (A.First == INDEX_NONE || Start < A.FirstStart))
			{
				A.First = Node;
				A.FirstStart = Start;
			}
			if (End != 0 && (A.Last == INDEX_NONE || End > A.LastEnd))
			{
				A.Last = Node;
				A.LastEnd = End;
			}
			if (Start != 0 && End >= Start)
			{
				A.Occupancy += End - Start;
			}
		}

		// Pass 2: each stage's recurrence, all queried against one shared topology.
		// A frame that does not sort still proceeds: each query answers Cycle without sweeping, and single-node stages report their own duration.
		static thread_local FPathScratch Scratch;
		BuildFrameTopology(Frame, Scratch);

		FCriticalPath Path;

		for (int32 Stage = 1; Stage < NumStages; ++Stage)
		{
			FAccum const& A = Accum[Stage];
			if (A.First == INDEX_NONE || A.Last == INDEX_NONE)
			{
				continue;
			}

			FStage Result;
			Result.Id        = FStageId(Stage);
			Result.FirstNode = A.First;
			Result.LastNode  = A.Last;
			Result.NumNodes  = A.Num;
			Result.Occupancy = A.Occupancy;

			if (A.First == A.Last)
			{
				// A single node needs no walk and its answer is exact, so Walked rather than the default, which a filter would reject as unmeasured.
				Result.Recurrence = A.Occupancy;
				Result.Slack      = 0;
				Result.Result     = ECriticalPathResult::Walked;
			}
			else if (WalkFramePath</*bWantPath*/ false>(Frame, Scratch, A.First, A.Last, Path))
			{
				Result.Recurrence = Path.Work;
				Result.Slack      = Path.Slack;
				Result.Result     = Path.Result;
			}
			else
			{
				// Kept rather than dropped, so the caller can tell an idle stage from one the walk could not measure.
				Result.Result = Path.Result;
			}

			if (GVerifyCriticalPath && A.First != A.Last)
			{
				FCriticalPath Reference;
				ComputeCriticalPath(Frame, A.Last, Reference, A.First);

				ensureMsgf(Reference.Result == Result.Result
						&& Reference.Work == Result.Recurrence
						&& Reference.Slack == Result.Slack
					, TEXT("Stage %s walked differently against the shared topology: %s W:%llu S:%llu, ")
					  TEXT("standalone %s W:%llu S:%llu (frame serial: %llu).")
					, GetStageName(FStageId(Stage))
					, LexToString(Result.Result), Result.Recurrence, Result.Slack
					, LexToString(Reference.Result), Reference.Work, Reference.Slack
					, Frame.FrameSerial);
			}

			Result.bChainBroken = Result.Occupancy > Result.Recurrence;
			if (Result.bChainBroken)
			{
				++Out.NumChainBroken;
			}

			const int32 Index = Out.Stages.Add(Result);
			if (Result.Recurrence > Out.Period)
			{
				Out.Period  = Result.Recurrence;
				Out.Slowest = Index;
			}
		}

		// Pass 3: the frame's own path, ending at whichever Present stage flipped last.
		for (FStage const& Stage : Out.Stages)
		{
			if (GetStageKind(Stage.Id) != EStageKind::Present)
			{
				continue;
			}

			if (Out.FrameSink == INDEX_NONE || Frame.EndCycles[Stage.LastNode] > Frame.EndCycles[Out.FrameSink])
			{
				Out.FrameSink = Stage.LastNode;
			}
		}

		if (Out.FrameSink != INDEX_NONE)
		{
			WalkFramePath</*bWantPath*/ true>(Frame, Scratch, INDEX_NONE, Out.FrameSink, Out.FramePath);

			if (GVerifyCriticalPath)
			{
				FCriticalPath Reference;
				ComputeCriticalPath(Frame, Out.FrameSink, Reference);

				ensureMsgf(Reference.Result == Out.FramePath.Result
						&& Reference.Work == Out.FramePath.Work
						&& Reference.Slack == Out.FramePath.Slack
						&& Reference.Path == Out.FramePath.Path
					, TEXT("Frame path walked differently against the shared topology: %s W:%llu S:%llu N:%d, ")
					  TEXT("standalone %s W:%llu S:%llu N:%d (frame serial: %llu).")
					, LexToString(Out.FramePath.Result), Out.FramePath.Work, Out.FramePath.Slack, Out.FramePath.Path.Num()
					, LexToString(Reference.Result), Reference.Work, Reference.Slack, Reference.Path.Num()
					, Frame.FrameSerial);
			}
		}

		return Out.Slowest != INDEX_NONE;
	}

	void VerifyFrameClosure(FDecodedFrame const& JustMeasured)
	{
		using namespace Private;

		if (!GVerifyFrameClosure || JustMeasured.FrameSerial == 0)
		{
			return;
		}

		// Shallower than the stream ring, so an entry is still decodable when its turn comes.
		// Per-slot counts tell one thread consistently finishing late apart from every thread occasionally doing so.
		static constexpr int32 Depth = 4;
		struct FSeen
		{
			uint64 Serial   = 0;
			int32  NumNodes = 0;
			uint32 SlotNumNodes[FNodeHandle::MaxThreadSlots] = {};
		};
		static FSeen Seen[Depth];
		static int32 Next = 0;

		FSeen& Slot = Seen[Next];
		Next = (Next + 1) % Depth;

		if (Slot.Serial != 0 && Slot.Serial != JustMeasured.FrameSerial)
		{
			static FDecodedFrame Recheck;
			if (DecodeFrame(Slot.Serial, Recheck))
			{
				const int32 Grew = Recheck.NumNodes() - Slot.NumNodes;
				if (Grew > 0)
				{
					GNumFramesGrewAfterClose.fetch_add(1, std::memory_order_relaxed);

					TStringBuilder<256> Late;
					for (uint32 ThreadSlot = 0; ThreadSlot < FNodeHandle::MaxThreadSlots; ++ThreadSlot)
					{
						const uint32 Now = Recheck.ThreadNumNodes[ThreadSlot];
						const uint32 Was = Slot.SlotNumNodes[ThreadSlot];
						if (Now <= Was)
						{
							continue;
						}

						// The slot's first node carries its stage, which names the thread better than a slot number does.
						const int32    Base  = Recheck.ThreadBase[ThreadSlot];
						const FStageId Stage = Recheck.NodeStage.IsValidIndex(Base) ? Recheck.NodeStage[Base] : NoStage;
						const TCHAR*   Name  = GetStageName(Stage);

						Late.Appendf(TEXT(" slot%u(%ls)+%u"), ThreadSlot, Name ? Name : TEXT("untracked"), Now - Was);
					}

					UE_LOGF(LogTaskTiming, Warning,
						"frame %" UINT64_FMT " gained %d nodes after it was measured (%d -> %d), from:%ls. "
						"The RHI published it before it was finished, and every stage measured on it read short.",
						Slot.Serial, Grew, Slot.NumNodes, Recheck.NumNodes(), Late.ToString());
				}
			}
		}

		Slot.Serial   = JustMeasured.FrameSerial;
		Slot.NumNodes = JustMeasured.NumNodes();

		check(JustMeasured.ThreadNumNodes.Num() == FNodeHandle::MaxThreadSlots);
		FMemory::Memcpy(Slot.SlotNumNodes, JustMeasured.ThreadNumNodes.GetData(), sizeof(Slot.SlotNumNodes));
	}

	void ReportStagePeriods(FStagePeriods const& Periods)
	{
		using namespace Private;

		const double MsPerCycle = FPlatformTime::GetSecondsPerCycle64() * 1000.0;

		TRACE_FLOAT_VALUE(TEXT("TaskTiming/PeriodMs"),      double(Periods.Period) * MsPerCycle);
		TRACE_INT_VALUE  (TEXT("TaskTiming/SlowestStage"),  Periods.Slowest != INDEX_NONE ? int64(Periods.Stages[Periods.Slowest].Id) : 0);
		TRACE_INT_VALUE  (TEXT("TaskTiming/StagesMeasured"), int64(Periods.Stages.Num()));
		TRACE_INT_VALUE  (TEXT("TaskTiming/ChainBroken"),    int64(Periods.NumChainBroken));
		TRACE_INT_VALUE  (TEXT("TaskTiming/GrewAfterClose"), int64(GNumFramesGrewAfterClose.load(std::memory_order_relaxed)));

		static uint64 NumReports = 0;
		if (!GLogTaskTiming || (NumReports++ % 300) != 0)
		{
			return;
		}

		TStringBuilder<640> Detail;
		for (FStage const& Stage : Periods.Stages)
		{
			const TCHAR* Name = GetStageName(Stage.Id);
			Detail.Appendf(TEXT(" %ls=%.2f/%.2f/%.2fms(%d)%ls"),
				Name ? Name : TEXT("?"),
				double(Stage.Recurrence) * MsPerCycle,
				double(Stage.Occupancy)  * MsPerCycle,
				double(Stage.Slack)      * MsPerCycle,
				Stage.NumNodes,
				Stage.bChainBroken ? TEXT("!") : TEXT(""));
		}

		// If the RHI stops publishing frames this line simply stops appearing; silence is the symptom.
		UE_LOGF(LogTaskTiming, Display,
			"stages: period %.2f ms via '%ls' | broken %d | grew-after-close %" UINT64_FMT
			" | recurrence/occupancy/slack:%ls",
			double(Periods.Period) * MsPerCycle,
			Periods.Slowest != INDEX_NONE ? GetStageName(Periods.Stages[Periods.Slowest].Id) : TEXT("-"),
			Periods.NumChainBroken,
			GNumFramesGrewAfterClose.load(std::memory_order_relaxed),
			Detail.ToString());
	}

	FString DescribeCycle(FDecodedFrame const& Frame)
	{
		const int32 NumNodes = Frame.NumNodes();
		if (NumNodes == 0)
		{
			return {};
		}

		// Invert once into a child CSR: frames reach six figures of nodes, too many for a per-node rescan of the edges.
		const int32 NumEdges = Frame.EdgeSources.Num();

		TArray<uint32> ChildOffsets;
		ChildOffsets.SetNumZeroed(NumNodes + 1);
		for (uint32 Source : Frame.EdgeSources)
		{
			++ChildOffsets[Source + 1];
		}
		for (int32 Node = 0; Node < NumNodes; ++Node)
		{
			ChildOffsets[Node + 1] += ChildOffsets[Node];
		}

		TArray<uint32> ChildData;
		ChildData.SetNumUninitialized(NumEdges);
		{
			TArray<uint32> Cursors = ChildOffsets;
			for (int32 To = 0; To < NumNodes; ++To)
			{
				for (uint32 From : Frame.GetPrerequisites(To))
				{
					ChildData[Cursors[From]++] = uint32(To);
				}
			}
		}

		// Kahn, keeping the blocked set: every node left with prerequisites outstanding is on or downstream of a cycle.
		TArray<uint32> Remaining;
		Remaining.SetNumUninitialized(NumNodes);

		TArray<int32> Ready;
		for (int32 Node = 0; Node < NumNodes; ++Node)
		{
			Remaining[Node] = Frame.EdgeOffsets[Node + 1] - Frame.EdgeOffsets[Node];
			if (Remaining[Node] == 0)
			{
				Ready.Add(Node);
			}
		}

		for (int32 At = 0; At < Ready.Num(); ++At)
		{
			const int32 Node = Ready[At];
			for (uint32 Slot = ChildOffsets[Node]; Slot < ChildOffsets[Node + 1]; ++Slot)
			{
				const uint32 Child = ChildData[Slot];
				if (--Remaining[Child] == 0)
				{
					Ready.Add(int32(Child));
				}
			}
		}

		int32 Start = INDEX_NONE;
		for (int32 Node = 0; Node < NumNodes; ++Node)
		{
			if (Remaining[Node] != 0)
			{
				Start = Node;
				break;
			}
		}
		if (Start == INDEX_NONE)
		{
			return {};
		}

		// Walk back through blocked prerequisites until a node repeats; every blocked node has one, so the walk must close.
		TArray<int32> Trail;
		TArray<uint8> TrailOp;
		TBitArray<> OnTrail(false, NumNodes);
		int32 At = Start;
		while (!OnTrail[At])
		{
			OnTrail[At] = true;
			Trail.Add(At);

			// Over the CSR range rather than GetPrerequisites, so the edge's EdgeOp can be reported.
			int32 Next   = INDEX_NONE;
			uint8 NextOp = uint8(EOp::Num);
			for (uint32 Edge = Frame.EdgeOffsets[At]; Edge < Frame.EdgeOffsets[At + 1]; ++Edge)
			{
				const uint32 Prereq = Frame.EdgeSources[Edge];
				if (Remaining[Prereq] != 0)
				{
					Next   = int32(Prereq);
					NextOp = Frame.EdgeOp.IsValidIndex(int32(Edge)) ? Frame.EdgeOp[Edge] : uint8(EOp::Num);
					break;
				}
			}
			if (Next == INDEX_NONE)
			{
				return {};
			}
			TrailOp.Add(NextOp);
			At = Next;
		}

		// Trim the approach to the loop: only what follows the repeated node is the cycle itself.
		const int32 LoopStart = Trail.Find(At);
		TArrayView<int32 const> const Loop   = MakeArrayView(Trail).RightChop(LoopStart);
		TArrayView<uint8 const> const LoopOp = MakeArrayView(TrailOp).RightChop(LoopStart);

		auto SlotOf = [&Frame](int32 Node, int32& OutLocal)
		{
			for (int32 Slot = 0; Slot < Frame.ThreadBase.Num(); ++Slot)
			{
				const int32 Base = Frame.ThreadBase[Slot];
				if (Base != INDEX_NONE && Base <= Node && Node < Base + int32(Frame.ThreadNumNodes[Slot]))
				{
					OutLocal = Node - Base;
					return Slot;
				}
			}
			OutLocal = INDEX_NONE;
			return int32(INDEX_NONE);
		};

		// Each node listed is a prerequisite of the one before it, and the last is a prerequisite of the first.
		TStringBuilder<512> Out;
		Out.Appendf(TEXT("%d nodes:"), Loop.Num());
		for (int32 Index = 0; Index < Loop.Num(); ++Index)
		{
			const int32 Node  = Loop[Index];
			int32       Local = INDEX_NONE;
			const int32 Slot  = SlotOf(Node, Local);

			Out.Appendf(TEXT(" [%d slot %d local %d start %" UINT64_FMT " end %" UINT64_FMT "] <-%s"),
				Node, Slot, Local, Frame.StartCycles[Node], Frame.EndCycles[Node],
				LexToString(LoopOp.IsValidIndex(Index) ? EOp(LoopOp[Index]) : EOp::Num));
		}
		return FString(Out);
	}

	FString DescribeUntimedNodes(FDecodedFrame const& Frame, int32 MaxNodes)
	{
		const int32 NumNodes = Frame.NumNodes();

		TArray<int32> OutDegree;
		OutDegree.SetNumZeroed(NumNodes);
		for (uint32 Source : Frame.EdgeSources)
		{
			++OutDegree[Source];
		}

		TStringBuilder<512> Out;
		int32 NumFound = 0;
		for (int32 Node = 0; Node < NumNodes; ++Node)
		{
			if (Frame.StartCycles[Node] != 0 || Frame.EndCycles[Node] != 0)
			{
				continue;
			}

			++NumFound;
			if (NumFound > MaxNodes)
			{
				continue;
			}

			int32 Slot = INDEX_NONE, Local = INDEX_NONE;
			uint32 NumOnThread = 0;
			for (int32 At = 0; At < Frame.ThreadBase.Num(); ++At)
			{
				const int32 Base = Frame.ThreadBase[At];
				if (Base != INDEX_NONE && Base <= Node && Node < Base + int32(Frame.ThreadNumNodes[At]))
				{
					Slot        = At;
					Local       = Node - Base;
					NumOnThread = Frame.ThreadNumNodes[At];
					break;
				}
			}

			Out.Appendf(TEXT(" [%d slot %d local %d of %u%s out %d in"),
				Node, Slot, Local, NumOnThread,
				(Local != INDEX_NONE && Local == int32(NumOnThread) - 1) ? TEXT(" last") : TEXT(""),
				OutDegree[Node]);

			// A Launch-minted node never started should carry only its Launch edge; any other names a second writer path claiming the index.
			for (uint32 At = Frame.EdgeOffsets[Node]; At < Frame.EdgeOffsets[Node + 1]; ++At)
			{
				Out.Appendf(TEXT(" %u/%s"), Frame.EdgeSources[At],
					Frame.EdgeOp.IsValidIndex(int32(At)) ? LexToString(EOp(Frame.EdgeOp[At])) : TEXT("?"));
			}
			Out.Append(TEXT("]"));
		}

		if (NumFound == 0)
		{
			return {};
		}
		return FString::Printf(TEXT("%d untimed:%s%s"), NumFound, *FString(Out),
			NumFound > MaxNodes ? TEXT(" ...") : TEXT(""));
	}

	void GetCrossFrameStackCounts(uint32& OutSkipped, uint32& OutSuppressed)
	{
		OutSkipped    = Private::GCrossFrameStackSkips.load(std::memory_order_relaxed);
		OutSuppressed = Private::GCrossFrameStackMisses.load(std::memory_order_relaxed);
	}

	TCHAR const* LexToString(EOp Op)
	{
		switch (Op)
		{
		case EOp::StartNew:      return TEXT("StartNew");
		case EOp::EndTop:        return TEXT("EndTop");
		case EOp::Launch:        return TEXT("Launch");
		case EOp::Pause:         return TEXT("Pause");
		case EOp::WaitBegin:     return TEXT("WaitBegin");
		case EOp::WaitEnd:       return TEXT("WaitEnd");
		case EOp::Mint:          return TEXT("Mint");
		case EOp::StartExisting: return TEXT("StartExisting");
		case EOp::Split:         return TEXT("Split");
		case EOp::SetStart:      return TEXT("SetStart");
		case EOp::SetEnd:        return TEXT("SetEnd");
		case EOp::PauseNode:     return TEXT("PauseNode");
		case EOp::Prereq:        return TEXT("Prereq");
		case EOp::SyncAbsolute:  return TEXT("SyncAbsolute");
		case EOp::SetStage:      return TEXT("SetStage");
		case EOp::Instant:       return TEXT("Instant");
		case EOp::InstantNew:    return TEXT("InstantNew");
		case EOp::Num:           return TEXT("(none)");
		}
		return TEXT("?");
	}

	TCHAR const* LexToString(ECriticalPathResult Result)
	{
		switch (Result)
		{
		case ECriticalPathResult::Walked:      return TEXT("walked");
		case ECriticalPathResult::NoRoot:      return TEXT("no-root");
		case ECriticalPathResult::NoSink:      return TEXT("no-sink");
		case ECriticalPathResult::Cycle:       return TEXT("cycle");
		case ECriticalPathResult::Unreachable: return TEXT("unreachable");
		}
		return TEXT("?");
	}

	bool GetStreamStats(uint64 FrameSerial, FStreamStats& OutStats)
	{
		using namespace Private;

		OutStats = FStreamStats{};

		FStreamTls& Tls = FTls::Get();
		if (Tls.Record == nullptr)
		{
			return false;
		}

		FFrameStream& Stream = Tls.Record->Ring[FrameSerial % FThreadRecord::RingSize];
		if (Stream.FrameSerial.load(std::memory_order_relaxed) != FrameSerial)
		{
			return false;
		}

		OutStats.NumBlocks = Stream.NumBlocks;
		OutStats.NumNodes  = Stream.NextLocalIndex;

		TArray<FStreamBlock*, TInlineAllocator<32>> Ordered;
		for (FStreamBlock* Block = Stream.Blocks; Block != nullptr; Block = Block->Next)
		{
			Ordered.Add(Block);
		}
		Algo::Reverse(Ordered);

		bool bFirst = true;
		uint64 Timestamp = 0;

		uint32 LaunchRun = 0;
		uint64 RunFirstTimestamp = 0;
		uint64 RunLastTimestamp  = 0;
		auto FlushLaunchRun = [&OutStats, &LaunchRun, &RunFirstTimestamp, &RunLastTimestamp]()
		{
			if (LaunchRun >= 2)
			{
				++OutStats.NumLaunchRuns;
				OutStats.LaunchesInRuns += LaunchRun;
				OutStats.NodesSavedByBatch += LaunchRun - 1;
				OutStats.MaxLaunchRun = FMath::Max(OutStats.MaxLaunchRun, LaunchRun);

				const uint64 Span = RunLastTimestamp - RunFirstTimestamp;
				OutStats.LaunchRunSpanTotal += Span;
				OutStats.LaunchRunSpanMax = FMath::Max(OutStats.LaunchRunSpanMax, Span);
			}
			LaunchRun = 0;
		};

		for (int32 Index = 0; Index < Ordered.Num(); ++Index)
		{
			FStreamBlock* Block = Ordered[Index];
			const bool bIsNewest = (Index == Ordered.Num() - 1);
			const uint32 Words = bIsNewest ? uint32(Stream.Cursor - Stream.BlockData) : Block->NumUsedWords;

			for (uint32 Word = 0; Word < Words; )
			{
				const uint64 W = Block->Data[Word];
				const EOp Op = Encoding::DecodeOp(W);
				if (uint32(Op) >= uint32(EOp::Num))
				{
					OutStats.bTimestampsMonotonic = false;
					FlushLaunchRun();
					return true;
				}

				const uint32 RecordWords = Encoding::NumWords[uint32(Op)];
				if (Word + RecordWords > Words)
				{
					break;
				}

				++OutStats.NumRecords;
				OutStats.NumWords += RecordWords;
				++OutStats.OpCounts[uint32(Op)];

				if (Op == EOp::SyncAbsolute)
				{
					Timestamp = Block->Data[Word + 1];
				}
				// Untimed ops; Mint's delta field holds a stage id, so reading it as a delta would diverge from the decoder's clock.
				else if (Op != EOp::Prereq && Op != EOp::Mint && Op != EOp::SetStage)
				{
					const int64 Delta = Encoding::DecodeDelta(W);
					if (Delta < 0 && Op != EOp::SetStart && Op != EOp::SetEnd && Op != EOp::PauseNode)
					{
						// Externally supplied timestamps (GPU times via SetStart/SetEnd/PauseNode) can go backwards; own-clock ones must not.
						OutStats.bTimestampsMonotonic = false;
					}
					Timestamp = uint64(int64(Timestamp) + Delta);
				}

				if (bFirst)
				{
					OutStats.FirstTimestamp = Timestamp;
					bFirst = false;
				}
				OutStats.LastTimestamp = Timestamp;

				// Runs may span blocks: a block boundary is an allocation detail, not a break in the launch loop.
				if (Op == EOp::Launch)
				{
					if (LaunchRun == 0)
					{
						RunFirstTimestamp = Timestamp;
					}
					RunLastTimestamp = Timestamp;
					++LaunchRun;
				}
				else
				{
					FlushLaunchRun();
				}

				Word += RecordWords;
			}
		}

		FlushLaunchRun();
		return true;
	}

	uint64 GetNumIndexOverflows()
	{
		return Private::GNumIndexOverflows.load(std::memory_order_relaxed);
	}

#if WITH_TESTS
	namespace Testing
	{
		FVirtualThread::FVirtualThread()
		{
			// Owned by the test rather than registered for thread-exit cleanup: it is not the calling thread's state.
			Private::FStreamTls* Tls = new Private::FStreamTls();
			Private::InitTls(*Tls);
			State = Tls;
		}

		FVirtualThread::~FVirtualThread()
		{
			// The FThreadRecord stays in the slot table so frames written through this thread remain decodable.
			delete static_cast<Private::FStreamTls*>(State);
			State = nullptr;
		}

		FVirtualThreadScope::FVirtualThreadScope(FVirtualThread& Thread)
		{
			Saved = Private::FTls::State;
			Private::FTls::State = static_cast<Private::FStreamTls*>(Thread.State);
		}

		FVirtualThreadScope::~FVirtualThreadScope()
		{
			Private::FTls::State = static_cast<Private::FStreamTls*>(Saved);
		}
	}
#endif
}

#endif // UE_TASK_TIMING_ENABLE
