// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM/Defines.h"
#include "VerseVM/Inline/VVMWriteBarrierInline.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMClass.h"
#include "VerseVM/VVMDebugger.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMGlobalProgram.h"
#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"
#include "VerseVM/VVMNativeProcedure.h"
#include "VerseVM/VVMReturnSlot.h"
#include "VerseVM/VVMTaskNativeHook.h"
#include "VerseVM/VVMTree.h"
#include "VerseVM/VVMValueObject.h"
#include "VerseVM/VVMWriteBarrier.h"

#include <atomic>

namespace Verse
{
struct FOp;
struct VFailureContext;

struct AUTORTFM_DISABLE VTask : VValueObject
	, TIntrusiveTree<VTask>
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VValueObject);
	COREUOBJECT_API static TGlobalHeapPtr<VEmergentType> EmergentType;

	// A task is "running" when it is associated with a frame on the native stack.
	// This includes a running interpreter (even if it is just on the `YieldTask` chain), and native
	// functions like `CancelChildren`.
	// Running tasks can only be resumed by falling through a sequence of yields and native returns.
	// This is independent of `Phase`, as both active and cancelling tasks may suspend.
	bool bRunning{true};

	// See the note on the implementation of Cancel.
	enum class EPhase : int8
	{
		Active,
		CancelRequested,
		CancelStarted,
		CancelUnwind,
		Canceled,
	};
	EPhase Phase{EPhase::Active};

	bool bAwaitInitializing{false};
	// When the task is in an await, points to the start of the await body.
	// A read during an await registers the current Task/AwaitPC pair with the VRef.
	// This field is only meaningful when the effect token is concrete.
	FOp* AwaitPC{nullptr};

	// Await arming epochs. Arming an await, leaving it, ending the task and terminating it each take a new value from
	// AwaitArmingEpoch, which awaiter entries are stamped with. It is never rolled back, so no value is reused.
	// CommittedAwaitArmingEpoch catches up when the outermost transaction that took a value commits (at once outside a
	// transaction). The collector prunes entries stamped below it rather than reading bRunning or ResumePC, which it
	// cannot synchronize with, so a bump that a transaction later rolls back never makes an entry look stale. Relaxed
	// suffices: a stale read only keeps an entry for longer.
	std::atomic<uint64> AwaitArmingEpoch{0};
	std::atomic<uint64> CommittedAwaitArmingEpoch{0};

	// Set when the transaction that ended this task commits, when the task is terminated, or when the transaction that
	// created it rolls back, so the collector can drop a ref's link to its finished live task without reading ResumePC,
	// which a rollback can restore.
	std::atomic<bool> bEndCommitted{false};

	// To be run on resume or unwind. May point back to the resumer.
	TWriteBarrier<VTaskNativeHook> NativeDefers;

	// Currently tracked suspended native Await() calls.
	// Invoked in FIFO order when this task completes.
	TWriteBarrier<VTaskNativeHook> NativeAwaitsHead;
	TWriteBarrier<VTaskNativeHook> NativeAwaitsTail;

	// Where execution should continue when resuming.
	FOp* ResumePC{nullptr};
	TWriteBarrier<VHeapFrame> ResumeFrame;
	FReturnSlot ResumeSlot; // May point into ResumeFrame or one of its ancestors.

	// Where execution should continue when suspending.
	FOp* YieldPC;
	VFramePtr YieldFrame;
	TWriteBarrier<VTask> YieldTask;

	// First VFrame of this task (created with null CallerFrame by CallTask).
	// When walking VFrame::CallerFrame's we need this to determine where a task
	// boundary is via 'CurrentFrame == RootFrame' in which case we follow our tasks YieldFrame
	TWriteBarrier<VHeapFrame> RootFrame;

	// Where execution should continue when complete.
	TWriteBarrier<VValue> Result;
	TWriteBarrier<VTask> LastAwait;
	TWriteBarrier<VTask> LastCancel;

	// Links for the containing LastCancel or LastAwait list.
	TWriteBarrier<VTask> PrevTask;
	TWriteBarrier<VTask> NextTask;

	// The task group associated with this task.
	// TODO(SOL-5927): Remove this field when moving away from content scope-based termination.
	TWriteBarrier<VTaskGroup> TaskGroup;

	COREUOBJECT_API static void BindStruct(FAllocationContext Context, VClass& TaskClass);
	COREUOBJECT_API static void BindStructTrivial(FAllocationContext Context);

	static VTask& New(FAllocationContext Context, FOp* YieldPC, VFrame* YieldFrame, VTask* YieldTask, VTask* Parent, VHeapFrame* InRootFrame = nullptr)
	{
		VEmergentType& TaskEmergentType = *EmergentType;
		uint64 NumIndexedFields = TaskEmergentType.Shape->NumIndexedFields;
		return *new (AllocateCell(Context, StaticCppClassInfo, NumIndexedFields)) VTask(Context, TaskEmergentType, YieldPC, YieldFrame, YieldTask, Parent, InRootFrame);
	}

	COREUOBJECT_API void AddToTaskGroup(FAllocationContext Context);
	COREUOBJECT_API bool RemoveFromTaskGroup(FAllocationContext Context);

	/**
	 * Terminates this task and all of its child sub-tasks. This immediately sets their phase to canceled.
	 * This is only safe if we are in the process of unwinding the stack, or the stack is already empty.
	 * Only a top-level task should be terminated. This is not done transactionally and cannot be rolled back.
	 */
	COREUOBJECT_API void Terminate(FAllocationContext Context);

	/** Returns the total number of child tasks beneath this task (including children-of-children). */
	COREUOBJECT_API int64 GetNumChildrenRecursively() const;

	COREUOBJECT_API FOpResult::EKind Resume(FRunningContext Context, VValue ResumeArgument);
	COREUOBJECT_API FOpResult::EKind Unwind(FRunningContext Context);

	AUTORTFM_ENABLE bool Active() const { return Phase < EPhase::CancelStarted && !Result; }
	AUTORTFM_ENABLE bool Completed() const { return !!Result; }

	// Cancel this task from the context of CurrentTask. If CurrentTask is null, this is fire-and-forget.
	COREUOBJECT_API FOpResult Cancel(FRunningContext Context, VTask* CurrentTask);

	COREUOBJECT_API static FOpResult ActiveImpl(FRunningContext Context, VValue Scope, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FOpResult CompletedImpl(FRunningContext Context, VValue Scope, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FOpResult CancelingImpl(FRunningContext Context, VValue Scope, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FOpResult CanceledImpl(FRunningContext Context, VValue Scope, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FOpResult UnsettledImpl(FRunningContext Context, VValue Scope, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FOpResult SettledImpl(FRunningContext Context, VValue Scope, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FOpResult UninterruptedImpl(FRunningContext Context, VValue Scope, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FOpResult InterruptedImpl(FRunningContext Context, VValue Scope, VNativeProcedure::Args Arguments);

	COREUOBJECT_API static FOpResult AwaitImpl(FRunningContext Context, VValue Scope, VNativeProcedure::Args Arguments);
	COREUOBJECT_API static FOpResult CancelImpl(FRunningContext Context, VValue Scope, VNativeProcedure::Args Arguments);

	void SetPhaseTransactionally(FAllocationContext Context, EPhase NewPhase)
	{
		Context.WriteTransactionally(Phase, NewPhase);
	}

	void SetResumePCTransactionally(FAllocationContext Context, FOp* NewResumePC)
	{
		Context.WriteTransactionally(ResumePC, NewResumePC);
	}

	void BumpAwaitArmingEpoch(FAllocationContext Context)
	{
		const uint64 NewEpoch = AwaitArmingEpoch.fetch_add(1, std::memory_order_relaxed) + 1;
		Context.OnCommit([this, NewEpoch] {
			CommitAwaitArmingEpoch(NewEpoch);
		});
	}

	// For non-transactional paths such as termination, whose effects are not rolled back either.
	void BumpAwaitArmingEpochNonTransactionally()
	{
		CommitAwaitArmingEpoch(AwaitArmingEpoch.fetch_add(1, std::memory_order_relaxed) + 1);
	}

	// Whether this task ever armed an await, and so can have awaiter entries.
	bool HasArmedAwait() const
	{
		return AwaitArmingEpoch.load(std::memory_order_relaxed) != 0;
	}

	void CommitAwaitArmingEpoch(uint64 NewEpoch)
	{
		uint64 CommittedEpoch = CommittedAwaitArmingEpoch.load(std::memory_order_relaxed);
		while (CommittedEpoch < NewEpoch && !CommittedAwaitArmingEpoch.compare_exchange_weak(CommittedEpoch, NewEpoch, std::memory_order_relaxed))
		{
		}
	}

	void SetYieldPCTransactionally(FAllocationContext Context, FOp* NewYieldPC)
	{
		Context.WriteTransactionally(YieldPC, NewYieldPC);
	}

	FOpResult::EKind RequestCancel(FRunningContext Context);
	FOpResult::EKind CancelChildren(FRunningContext Context);

	void Suspend(FAllocationContext Context)
	{
		Context.WriteTransactionally(bRunning, false);
	}

	void Resume(FAllocationContext Context)
	{
		Context.WriteTransactionally(bRunning, true);
	}

	void Park(FAllocationContext Context, TWriteBarrier<VTask>& LastTask)
	{
		V_DIE_IF(PrevTask || NextTask);
		if (LastTask)
		{
			PrevTask.SetTransactionally(Context, LastTask.Get());
			LastTask->NextTask.SetTransactionally(Context, this);
		}
		LastTask.SetTransactionally(Context, this);
	}

	void Unpark(FAllocationContext Context, TWriteBarrier<VTask>& LastTask)
	{
		if (LastTask.Get() == this)
		{
			V_DIE_IF(NextTask);
			LastTask.SetTransactionally(Context, PrevTask.Get());
		}
		if (PrevTask)
		{
			V_DIE_UNLESS(PrevTask->NextTask.Get() == this);
			PrevTask->NextTask.SetTransactionally(Context, NextTask.Get());
		}
		if (NextTask)
		{
			V_DIE_UNLESS(NextTask->PrevTask.Get() == this);
			NextTask->PrevTask.SetTransactionally(Context, PrevTask.Get());
		}
		PrevTask.ResetTransactionally(Context);
		NextTask.ResetTransactionally(Context);
	}

	template <typename FunctorType>
		requires(!TIsTFunction<std::decay_t<FunctorType>>::Value && std::is_invocable_r_v<void, std::decay_t<FunctorType>, FAllocationContext, VTask*>)
	void Defer(FAllocationContext Context, AUTORTFM_IMPLICIT_ENABLE FunctorType&& Func)
	{
		VTaskNativeHook& NewDefers = VTaskNativeHook::New(Context, Forward<FunctorType>(Func));
		NewDefers.Next.SetTransactionally(Context, NativeDefers.Get());
		NativeDefers.SetTransactionally(Context, NewDefers);
	}

	template <typename FunctorType>
		requires(!TIsTFunction<std::decay_t<FunctorType>>::Value && std::is_invocable_r_v<void, std::decay_t<FunctorType>, FAllocationContext, VTask*>)
	void DeferOpen(FAllocationContext Context, AUTORTFM_IMPLICIT_DISABLE FunctorType&& Func)
	{
		VTaskNativeHook& NewDefers = VTaskNativeHook::NewOpen(Context, Forward<FunctorType>(Func));
		NewDefers.Next.SetTransactionally(Context, NativeDefers.Get());
		NativeDefers.SetTransactionally(Context, NewDefers);
	}

	void ClearDefer(FAllocationContext Context)
	{
		NativeDefers.ResetTransactionally(Context);
	}

	template <typename FunctorType>
		requires(!TIsTFunction<std::decay_t<FunctorType>>::Value && std::is_invocable_r_v<void, std::decay_t<FunctorType>, FAllocationContext, VTask*>)
	FOpResult::EKind Await(FRunningContext Context, AUTORTFM_IMPLICIT_ENABLE FunctorType&& Func)
	{
		return Await(Context, VTaskNativeHook::New(Context, Func));
	}

	COREUOBJECT_API FOpResult::EKind ExecNativeDefer(FAllocationContext);
	COREUOBJECT_API FOpResult::EKind ExecNativeAwaits(FAllocationContext);

	struct FCallerSpec
	{
		FOp* PC;
		VHeapFrame* Frame;
		VRestValue* ReturnSlot;
	};
	COREUOBJECT_API static FCallerSpec MakeFrameForSpawn(FAllocationContext Context);

	COREUOBJECT_API static void InitializeGlobals(FAllocationContext Context);

	void AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth = 0);
	static void SerializeLayout(FAllocationContext Context, VTask*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

private:
	COREUOBJECT_API VTask(FAllocationContext Context, VEmergentType& TaskEmergentType, FOp* YieldPC, VFrame* YieldFrame, VTask* YieldTask, VTask* Parent, VHeapFrame* InRootFrame);

	COREUOBJECT_API FOpResult::EKind Await(FAllocationContext Context, VTaskNativeHook& Hook);

	COREUOBJECT_API void TerminateRecursively(FAllocationContext Context);
};

// A counting semaphore with room for a single waiting task. Used for structured concurrency.
struct AUTORTFM_DISABLE VSemaphore : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	TWriteBarrier<VTask> Await;

	static VSemaphore& New(FAllocationContext Context)
	{
		return *new (Context.AllocateFastCell(sizeof(VSemaphore))) VSemaphore(Context);
	}

	int32 IncrementCount(FAllocationContext Context, int32 Arg)
	{
		Context.WriteTransactionally(Count, Count + Arg);
		return Count;
	}

	int32 DecrementCount(FAllocationContext Context, int32 Arg)
	{
		Context.WriteTransactionally(Count, Count - Arg);
		return Count;
	}

private:
	VSemaphore(FAllocationContext Context)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
	{
	}

	int32 Count{0};
};
} // namespace Verse

#endif
