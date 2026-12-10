// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM.h"
#include "CoreMinimal.h"
#include "UObject/Class.h"
#include "UObject/ObjectPtr.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMOpResult.h"
#include "VerseVM/VVMVerse.h"
#include <type_traits>

#define WITH_VERSE_CALL_USE_AFTER_FREE_CHECK DO_CHECK

#if !WITH_VERSE_BPVM
#include "VerseVM/Inline/VVMEnterVMInline.h"
#include "VerseVM/VVMNativeConverter.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMVerseEnum.h"
#include "VerseVM/VVMWriteBarrier.h"

#if WITH_VERSE_CALL_USE_AFTER_FREE_CHECK
#include "VerseVM/VVMWeakCellMap.h"
// All TVerseCalls register in this global map, so when they return we can check if they are still valid
extern COREUOBJECT_API Verse::TGlobalHeapPtr<Verse::VWeakCellMap> GlobalValidVerseCallRegistry;
#endif
#endif

#if WITH_VERSE_BPVM
enum class ECoroutineResult : uint64;
#endif
namespace verse
{
class task;
}
enum class EVerseTrue : uint8;

class FVerseTask
{
public:
#if WITH_VERSE_BPVM
	TObjectPtr<verse::task> _Task = nullptr;
#else
	Verse::TWriteBarrier<Verse::VTask> _Task;
	TSharedPtr<verse::FContentScope> _Scope;
#endif

	FVerseTask() = default;

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	FVerseTask(const FVerseTask& Other)
		: _Scope(Other._Scope)
	{
		_Task.SetTransactionallyIfClosed(Verse::FAllocationContextPromise(), Other._Task.Get());
	}
	FVerseTask& operator=(const FVerseTask& Other)
	{
		_Task.SetTransactionallyIfClosed(Verse::FAllocationContextPromise(), Other._Task.Get());
		_Scope = Other._Scope;
		return *this;
	}
#endif

	FVerseTask(std::nullptr_t)
	{
	}

#if WITH_VERSE_BPVM
	FVerseTask(verse::task* Task)
		: _Task(Task)
	{
	}
#else
	FVerseTask(Verse::FAllocationContext Context, Verse::VTask* Task)
	{
		_Task.SetTransactionallyIfClosed(Context, Task);
	}

	FVerseTask(Verse::FAllocationContext Context, Verse::VTask* Task, TSharedPtr<verse::FContentScope> Scope)
		: FVerseTask(Context, Task)
	{
		_Scope = MoveTemp(Scope);
	}
#endif

	operator bool() const
	{
		return _Task.Get() != nullptr;
	}
	friend bool operator==(const FVerseTask& A, const FVerseTask& B) { return A._Task == B._Task; }

#if WITH_VERSE_BPVM
	void AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedObject(_Task);
	}

	bool IsValid() const;
#else  // WITH_VERSE_BPVM
	void AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedVerseValue(_Task);
	}

	bool IsValid() const { return static_cast<bool>(*this); }
#endif // WITH_VERSE_BPVM

	TOptional<EVerseTrue> Active() const;
	TOptional<EVerseTrue> Completed() const;

	// Run `F` when this task completes, is canceled, or is terminated.
	template <typename TFunc>
	AUTORTFM_OPEN void Await(verse::FExecutionContext ExecContext, TFunc&& F);

	void Cancel(verse::FExecutionContext ExecContext);

	template <typename TResult>
	V_AUTORTFM_OPEN TResult GetResult();
};

// Helper template used in UHT definitions so that the return type is encoded as part of the API declaration
template <typename TResult>
class TVerseTask : public FVerseTask
{
public:
	TVerseTask() = default;
	TVerseTask(std::nullptr_t) {}
	TVerseTask(const FVerseTask& rhs)
		: FVerseTask(rhs) {}

#if WITH_VERSE_BPVM
	TVerseTask(verse::task* Task)
		: FVerseTask(Task)
	{
	}
#else
	TVerseTask(Verse::FAllocationContext Context, Verse::VTask* Task)
		: FVerseTask(Context, Task)
	{
	}
#endif

	friend bool operator==(const TVerseTask& A, const TVerseTask& B)
	{
		return A._Task == B._Task;
	}
	friend bool operator==(const FVerseTask& A, const TVerseTask& B) { return A._Task == B._Task; }
	friend bool operator==(const TVerseTask& A, const FVerseTask& B) { return A._Task == B._Task; }

	TResult GetResult() { return FVerseTask::GetResult<TResult>(); }
};

#if WITH_VERSE_BPVM
class FVerseResult
{
public:
	FVerseResult(ECoroutineResult InResult)
		: Result(InResult) {}
	bool IsComplete() const;

	// The result a native coroutine returns to suspend the calling task.
	static FVerseResult Suspend();

private:
	ECoroutineResult Result;
};
#else
class FVerseResult
{
public:
	enum EKind
	{
		Return, // No result. Value is uninitialized. Returned by `Call.Return()` on a suspended task.
		Resume, // Result contained in Value. Returned by `Call.Return()` on a running task.
		Yield,  // No result yet. Value is uninitialized. Returned by `Call.Suspend()` on a running task.
		Error,  // A runtime error occurred, and an exception was raised. Value is undefined.
	};

	EKind Kind;
	Verse::VValue Value;

	FVerseResult(EKind Kind, Verse::VValue Value = Verse::VValue())
		: Kind(Kind)
		, Value(Value)
	{
	}

	bool IsComplete() const { return Kind == Resume; }

	bool IsError() const { return Kind == Error; }

	// The result a native coroutine returns to suspend the calling task.
	static FVerseResult Suspend() { return {Yield}; }
};
#endif

/// An invocation of a Verse native coroutine. May be null.
///
/// Each native coroutine has a `TVerseCall<TResult> Call` parameter, which it uses to suspend and
/// resume the current task. To suspend the task, it returns `Call.Suspend()` (usually also saving
/// the `Call` somewhere). To return from the call and resume the task, it calls `Call.Return(Result)`.
/// For example:
///
/// FVerseResult MyCoroutine(TVerseCall<int64> Call, int64 X)
/// {
///		if (ShouldReturnImmediately()) { return Call.Return(ExecContext, 3 * X); }
///		auto Handle = RunLater([Call]() { Call.Return(ExecContext, 5 * X); });
///		Call.Defer(ExecContext, [=] { CleanUp(Handle); });
///		return Call.Suspend(ExecContext);
/// }
template <typename TResult>
class TVerseCall
{
public:
#if WITH_VERSE_BPVM
	// The callee coroutine frame.
	TObjectPtr<verse::task> _Callee = nullptr;
#else  // !WITH_VERSE_BPVM
	// The task that made the call. On entry to the callee, the caller is at the top of its stack.
	Verse::TWriteBarrier<Verse::VTask> _Task;
	// The content scope associated with the call. (In BPVM, this is part of the task.)
	TSharedPtr<verse::FContentScope> _Scope;
#endif // WITH_VERSE_BPVM

	TVerseCall() = default;

#if WITH_VERSE_BPVM
	TVerseCall(const TVerseCall&) = default;
	TVerseCall& operator=(const TVerseCall&) = default;

	TVerseCall(TVerseCall&& Other)
		: _Callee(Other._Callee)
	{
		Other._Callee = nullptr;
	}
	TVerseCall& operator=(TVerseCall&& Other)
	{
		_Callee = Other._Callee;
		Other._Callee = nullptr;
		return *this;
	}
#else
	TVerseCall(const TVerseCall& Other)
		: _Scope(Other._Scope)
	{
		_Task.SetTransactionallyIfClosed(Verse::FAllocationContextPromise(), Other._Task.Get());
	}
	TVerseCall& operator=(const TVerseCall& Other)
	{
		_Task.SetTransactionallyIfClosed(Verse::FAllocationContextPromise(), Other._Task.Get());
		_Scope = Other._Scope;
		return *this;
	}

	TVerseCall(TVerseCall&& Other)
		: _Scope(MoveTemp(Other._Scope))
	{
		_Task.SetTransactionallyIfClosed(Verse::FAllocationContextPromise(), Other._Task.Get());
		Other._Task.ResetTransactionallyIfClosed(Verse::FAllocationContextPromise());
	}
	TVerseCall& operator=(TVerseCall&& Other)
	{
		_Task.SetTransactionallyIfClosed(Verse::FAllocationContextPromise(), Other._Task.Get());
		Other._Task.ResetTransactionallyIfClosed(Verse::FAllocationContextPromise());
		_Scope = MoveTemp(Other._Scope);
		return *this;
	}
#endif

	TVerseCall(std::nullptr_t)
	{
	}

#if WITH_VERSE_BPVM
	// Non-const copy constructor prevents the RetVal constructor from being used for copies.
	TVerseCall(TVerseCall&) = default;

	// Build a `TVerseCall` from a non-void callee's coroutine frame.
	TVerseCall(verse::task* Callee)
		: _Callee(Callee)
	{
	}
#else // !WITH_VERSE_BPVM
	// Build a `TVerseCall` from the current active task.
	template <typename T = TResult>
	TVerseCall(Verse::FRunningContext Context)
	{
		Verse::VTask* Task = nullptr;
		AutoRTFM::Open([&] {
			if (const Verse::FNativeFrame* NativeFrame = Context.NativeFrame())
			{
				Task = NativeFrame->Task;
			}
#if WITH_VERSE_CALL_USE_AFTER_FREE_CHECK
			if (Task)
			{
				GlobalValidVerseCallRegistry->Add(Context, Task, &Verse::GlobalFalse());
			}
#endif
		});
		_Task.SetTransactionallyIfClosed(Context, Task);
		_Scope = verse::FContentScopeGuard::GetActiveScope();
	}

#if WITH_VERSE_CALL_USE_AFTER_FREE_CHECK
	// Note: We do not call CheckForUseAfterFree() during destruction since we're just destructing but not using it
	void CheckForUseAfterFree(Verse::FAccessContext Context) const
	{
		if (_Task && GlobalValidVerseCallRegistry)
		{
			V_DIE_UNLESS_MSG(GlobalValidVerseCallRegistry->Find(Context, _Task.Get()), "The VTask stored in a TVerseCall was garbage collected. Please make sure all suspended TVerseCalls are either visited by GC via AddReferencedObjects (preferred), or wrapped in a TStrongVerseCall while being stored.");
		}
	}
#endif
#endif // WITH_VERSE_BPVM

#if WITH_VERSE_BPVM
	explicit operator bool() const;
	friend bool operator==(const TVerseCall& A, const TVerseCall& B) { return A._Callee == B._Callee; }
	friend uint32 GetTypeHash(TVerseCall Value) { return GetTypeHash(Value._Callee); }

	void AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedObject(_Callee);
	}

	void AddRef();
	void ReleaseRef();
#else  // !WITH_VERSE_BPVM
	explicit operator bool() const
	{
		return _Task.Get() != nullptr;
	}
	friend bool operator==(const TVerseCall& A, const TVerseCall& B) { return A._Task == B._Task && A._Scope == B._Scope; }
	friend uint32 GetTypeHash(TVerseCall Value) { return HashCombine(GetTypeHash(Value._Task), GetTypeHash(Value._Scope)); }

	void AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedVerseValue(_Task);
	}

	void AddRef()
	{
		if (_Task)
		{
			AutoRTFM::Open([this] { _Task->AddRef(Verse::FAccessContextPromise{}); });
			AutoRTFM::OnAbort([Task = _Task.Get()] { Task->ReleaseRef(); });
		}
	}

	void ReleaseRef()
	{
		if (_Task)
		{
			AutoRTFM::OnCommit([Task = _Task.Get()] { Task->ReleaseRef(); });
		}
	}

	template <typename TVisitor>
	friend void Visit(TVisitor& Visitor, TVerseCall& Value)
	{
		Visitor.Visit(Value._Task, TEXT("Task"));
	}
#endif // WITH_VERSE_BPVM

	// Run `F` when the caller is resumed, or the task is canceled or terminated.
	template <typename TFunc>
	void Defer(verse::FExecutionContext ExecContext, AUTORTFM_IMPLICIT_ENABLE TFunc F) const;

	// Clear Defer callback
	V_AUTORTFM_OPEN void ClearDefer() const;

	// Suspend the calling task to be resumed with a future call to `Return`.
	FVerseResult Suspend(verse::FExecutionContext ExecContext) const;

	// Resume the caller of a non-void callee coroutine.
	template <typename T, std::enable_if_t<!std::is_void_v<T>, int> = 0>
	FVerseResult Return(verse::FExecutionContext ExecContext, T&& RetVal) const;

	// Resume the caller of a void callee coroutine.
	template <typename T = TResult, std::enable_if_t<std::is_void_v<T>, int> = 0>
	FVerseResult Return(verse::FExecutionContext ExecContext) const;

protected:
#if WITH_VERSE_BPVM
	void Reset()
	{
		_Callee = nullptr;
	}
#else
	void Reset()
	{
		_Task.ResetTransactionallyIfClosed(Verse::FAllocationContextPromise());
		_Scope.Reset();
	}
#endif
};

// RAII wrapper for storing a TVerseCall in lambda captures or other containers that are hard to reach by visitors
// Use only as last resort when a visitor pattern is extremely difficult to implement
template <typename TResult>
class TStrongVerseCall : public TVerseCall<TResult>
{
public:
	TStrongVerseCall(const TStrongVerseCall& Other)
		: TVerseCall<TResult>(Other)
	{
		TVerseCall<TResult>::AddRef();
	}

	TStrongVerseCall(TStrongVerseCall&& Other)
		: TVerseCall<TResult>(MoveTemp(Other))
	{
		Other.Reset();
	}

	TStrongVerseCall(const TVerseCall<TResult>& Call)
		: TVerseCall<TResult>(Call)
	{
		TVerseCall<TResult>::AddRef();
	}

	~TStrongVerseCall()
	{
		TVerseCall<TResult>::ReleaseRef();
	}

	// Implement if needed but prohibited for now so that the reference count stays correct
	TStrongVerseCall& operator=(const TStrongVerseCall&) = delete;
	TStrongVerseCall& operator=(TStrongVerseCall&&) = delete;
};

#if !WITH_VERSE_BPVM
inline TOptional<EVerseTrue> FVerseTask::Active() const
{
	return _Task->Active() ? EVerseTrue::Value : TOptional<EVerseTrue>{};
}

inline TOptional<EVerseTrue> FVerseTask::Completed() const
{
	return _Task->Completed() ? EVerseTrue::Value : TOptional<EVerseTrue>{};
}

template <typename TFunc>
void FVerseTask::Await(verse::FExecutionContext ExecContext, AUTORTFM_IMPLICIT_ENABLE TFunc&& F)
{
#if UE_AUTORTFM_ENABLED
	static constexpr autortfm_mode FunctorTypeAutoRTFMMode = AutoRTFM::CallMode<TFunc, FVerseTask>;
	static_assert(!AutoRTFM::IsDisabled(FunctorTypeAutoRTFMMode), "TFunc must not be AutoRTFM-disabled");
#endif

	ExecContext.GetContext().EnterVM([&] {
		Verse::FOpResult::EKind AwaitResult = _Task->Await(ExecContext.GetContext(), [F = Forward<TFunc>(F)](Verse::FAllocationContext Context, Verse::VTask* Task) {
			F(FVerseTask(Context, Task));
		});
		if (AwaitResult == Verse::FOpResult::Error)
		{
			// Returning from Open resumes AutoRTFM unwinding.
			return;
		}
	});
}

inline void FVerseTask::Cancel(verse::FExecutionContext ExecContext)
{
	if (_Scope->ShouldExecuteCodeWithThisScope())
	{
		verse::FContentScopeGuard Guard(_Scope.ToSharedRef());

		AutoRTFM::Open([&] {
			ExecContext.GetContext().EnterVM([&] {
				_Task->Cancel(ExecContext.GetContext(), nullptr);
			});
		});
	}
}

template <typename TResult>
TResult FVerseTask::GetResult()
{
	Verse::FAllocationContext Context = Verse::FAllocationContextPromise{};
	Verse::TFromVValue<TResult> ReturnValue;
	Verse::FOpResult ConvertResult = Verse::FNativeConverter::FromVValue(Context, _Task->Result.Get(), ReturnValue);
	V_DIE_UNLESS(ConvertResult.IsReturn());
	return ReturnValue.GetValue();
}

template <typename TResult>
template <typename TFunc>
void TVerseCall<TResult>::Defer(verse::FExecutionContext ExecContext, AUTORTFM_IMPLICIT_ENABLE TFunc F) const
{
	// Take F by value so any copy or move construction (e.g. of captured TSharedPtrs) happens in the caller in the closed.
	AutoRTFM::Open([&] {
		_Task->Defer(ExecContext.GetContext(), [F = MoveTemp(F)] AUTORTFM_ENABLE(Verse::FAccessContext, Verse::VTask*) mutable { F(); });
	});
}

template <typename TResult>
void TVerseCall<TResult>::ClearDefer() const
{
	Verse::FAllocationContext Context = Verse::FAllocationContextPromise{};
	_Task->ClearDefer(Context);
}

template <typename TResult>
FVerseResult TVerseCall<TResult>::Suspend(verse::FExecutionContext ExecContext) const
{
	return FVerseResult::Suspend();
}

template <typename TResult>
template <typename T, std::enable_if_t<!std::is_void_v<T>, int>>
FVerseResult TVerseCall<TResult>::Return(verse::FExecutionContext ExecContext, T&& RetVal) const
{
	FVerseResult Result{FVerseResult::Return};

	if (_Scope->ShouldExecuteCodeWithThisScope())
	{
		verse::FContentScopeGuard Guard(_Scope.ToSharedRef());

		// The VM consumes the result as a dynamically-shaped VValue, and ToVValue encodes from the
		// argument's static type, so convert to TResult first. A mismatched T would otherwise produce
		// a VValue of the wrong shape for the ops that consume it (BPVM's Return() assigned
		// into a result slot statically typed as TResult thus converting implicitly when possible).
		const TResult& NativeArgument = Forward<T>(RetVal);

		AutoRTFM::Open([&] {
			Verse::FRunningContext Context = ExecContext.GetContext();
#if WITH_VERSE_CALL_USE_AFTER_FREE_CHECK
			CheckForUseAfterFree(Context);
#endif
			Verse::VValue Argument = Verse::FNativeConverter::ToVValue(Context, NativeArgument);

			if (_Task->bRunning)
			{
				Verse::FOpResult::EKind DeferResult = _Task->ExecNativeDefer(Context);
				if (DeferResult == Verse::FOpResult::Error)
				{
					Result.Kind = FVerseResult::Error;
					return;
				}

				Result = {FVerseResult::Resume, Argument};
				return;
			}

			Context.EnterVM([&] { _Task->Resume(Context, Argument); });
		});
	}

	return Result;
}

template <typename TResult>
template <typename T, std::enable_if_t<std::is_void_v<T>, int>>
FVerseResult TVerseCall<TResult>::Return(verse::FExecutionContext ExecContext) const
{
	FVerseResult Result{FVerseResult::Return};

	if (_Scope->ShouldExecuteCodeWithThisScope())
	{
		verse::FContentScopeGuard Guard(_Scope.ToSharedRef());

		AutoRTFM::Open([&] {
			Verse::FRunningContext Context = ExecContext.GetContext();
#if WITH_VERSE_CALL_USE_AFTER_FREE_CHECK
			CheckForUseAfterFree(Context);
#endif
			Verse::VValue Argument = Verse::GlobalFalse();

			if (_Task->bRunning)
			{
				Verse::FOpResult::EKind DeferResult = _Task->ExecNativeDefer(Context);
				if (DeferResult == Verse::FOpResult::Error)
				{
					Result.Kind = FVerseResult::Error;
					return;
				}

				Result = {FVerseResult::Resume, Argument};
				return;
			}

			Context.EnterVM([&] {
				if (_Task->Resume(Context, Argument) == Verse::FOpResult::Error)
				{
					Result.Kind = FVerseResult::Error;
				};
			});
		});
	}

	return Result;
}

inline Verse::FOpResult Verse::FNativeConverter::FromVValue(FAllocationContext Context, const VValue Value, Verse::TFromVValue<FVerseTask>& OutNative)
{
	OutNative.Value._Task.Set(Context, Value.StaticCast<VTask>());
	return {FOpResult::Return};
}

#endif // !WITH_VERSE_BPVM
