// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM/Defines.h"
#include "Misc/ScopeExit.h"
#include "UObject/TopLevelAssetPath.h"
#include "VVMContextImpl.h"
#include "VVMHeap.h"
#include "VVMOpResult.h"
#include "VVMSubspace.h"

#include <type_traits>

namespace Verse
{
// Threads must always have a reference to the context. But we never point at the context directly. Instead,
// we use capability objects:
//
// - FContext: knows the context but can't do anything with it.
// - FIOContext: cannot access the heap or allocate; but it can reacquire access.
// - FAccessContext: can access the heap, but cannot allocate or relinquish access.
// - FRunningContext: can access the heap, relinquish access, check for handshakes, and switch to allocating.
// - FAllocationContext: can access the heap, allocate, but cannot relinquish access or check for handshakes.
// - FRunningContextPromise: for use in UE (and like clients) where the default state of a thread is running, but
//   the context isn't being passed around (like for VInt::operator+).
//
// The reason for all of this trouble is that we want the code to be clear about its contract with the GC at
// any point in the program. You can tell what a function can do to the heap by looking at what kind of context
// it takes.

struct FContext;
struct FIOContext;
struct FAccessContext;
struct FRunningContext;
struct FAllocationContext;
struct FHandshakeContext;
struct FStopRequest;
struct FHardHandshakeContext;
struct VBatchedRefs;
struct VFailureContext;
struct VValue;

enum class ERuntimeDiagnostic : uint16_t;

template <typename T>
struct TWriteBarrier;

enum class EIsInHandshake
{
	No,
	Yes
};

struct AUTORTFM_DISABLE FContext
{
	AUTORTFM_ENABLE FContext() = default;

	AUTORTFM_ENABLE FContext(const FContext& Other)
		: EncodedWord(Other.EncodedWord)
	{
		CheckBaseInvariants();
	}

	AUTORTFM_ENABLE FContext& operator=(const FContext&) = default;

	AUTORTFM_ENABLE EIsInHandshake IsInHandshake() const
	{
		return (EncodedWord & IsInHandshakeBit) ? EIsInHandshake::Yes : EIsInHandshake::No;
	}

	bool operator==(const FContext& Other) const
	{
		return GetImpl() == Other.GetImpl();
	}

	AUTORTFM_ENABLE explicit operator bool() const
	{
		return !!GetImpl();
	}

	EContextHeapRole GetHeapRole() const
	{
		return GetImpl()->GetHeapRole();
	}

	void EnableManualStackScanning() const
	{
		GetImpl()->EnableManualStackScanning();
	}

	bool UsesManualStackScanning() const
	{
		return GetImpl()->UsesManualStackScanning();
	}

	// You can use this to guard calling ClearManualStackScanRequest(). But you don't have to, because that function will return
	// quickly if no manual stack scan has been requested!
	bool ManualStackScanRequested() const
	{
		return GetImpl()->ManualStackScanRequested();
	}

	// If a thread is using manual stack scanning, then it should periodically call this function.
	//
	// - It's not OK to call this function if you haven't enabled manual stack scanning. Calling this function if manual stack
	//   scanning is not enabled for this context will crash!
	// - It's OK to call this function if GC is not running. This function will quickly return in that case.
	// - It's OK to call this function if manual stack scanning hasn't been requested. This function will quickly return in that
	//   case.
	// - If you call this function, you have to make sure you have already somehow marked all roots associated with your context.
	//   The way UE GC does that is by calling this function at end of tick, when there are no roots associated with the main
	//   thread context!
	void ClearManualStackScanRequest() const
	{
		GetImpl()->ClearManualStackScanRequest();
	}

	bool IsInManuallyEmptyStack() const
	{
		return GetImpl()->IsInManuallyEmptyStack();
	}

	void SetIsInManuallyEmptyStack(bool bInIsInManuallyEmptyStack) const
	{
		GetImpl()->SetIsInManuallyEmptyStack(bInIsInManuallyEmptyStack);
	}

	static void AttachedDebugger()
	{
		FContextImpl::AttachedDebugger();
	}
	static void DetachedDebugger()
	{
		FContextImpl::DetachedDebugger();
	}

	AUTORTFM_ENABLE static FContext GetIfRunning()
	{
		if (FContextImpl* Impl = FContextImpl::GetCurrentImpl())
		{
			if (Impl->IsLive() && Impl->_NativeFrame != nullptr)
			{
				return FContext(Impl, EIsInHandshake::No);
			}
		}
		return FContext();
	}

	// Walk the Verse callstack and call OnFrame(Callee, PC, Frame) for each frame.
	// Stops early if OnFrame returns true.
	template <typename FrameCallback>
	AUTORTFM_INFER void WalkCallstack(const FrameCallback& OnFrame)
	{
		GetImpl()->WalkCallstack(OnFrame);
	}

	AUTORTFM_ENABLE void GetCurrentPC(FOp*& OutPC, VFrame*& OutFrame, VTask*& OutTask)
	{
		GetImpl()->GetCurrentPC(OutPC, OutFrame, OutTask);
	}

	VProcedure* ResolveCaller(int32 CallerDepth, bool& bOutIsNativeCaller)
	{
		return GetImpl()->ResolveCaller(CallerDepth, bOutIsNativeCaller);
	}

	COREUOBJECT_API void RaiseVerseRuntimeError(Verse::ERuntimeDiagnostic Diagnostic, const FText& ErrorMsg);

protected:
	friend class FHeap; // FHeap should try to use FContext API whenever possible, but sometimes it isn't practical.
	friend struct FIOContext;
	friend struct FStoppedWorld;
	friend struct FSamplingProfiler;

	AUTORTFM_ENABLE FContext(FContextImpl* Impl, EIsInHandshake IsInHandshake)
	{
		SetImpl(Impl);
		SetIsInHandshake(IsInHandshake);
		CheckBaseInvariants();
	}

	AUTORTFM_ENABLE void CheckBaseInvariants() const
	{
		checkSlow(GetImpl()->IsLive() || IsInHandshake() == EIsInHandshake::Yes);
	}

	AUTORTFM_ENABLE FContextImpl* GetImpl() const
	{
		return reinterpret_cast<FContextImpl*>(EncodedWord & ~IsInHandshakeBit);
	}

	AUTORTFM_ENABLE void SetImpl(FContextImpl* Impl)
	{
		EncodedWord = (EncodedWord & IsInHandshakeBit) | reinterpret_cast<uintptr_t>(Impl);
	}

	AUTORTFM_ENABLE void SetIsInHandshake(EIsInHandshake IsInHandshake)
	{
		EncodedWord = (EncodedWord & ~IsInHandshakeBit) | (IsInHandshake == EIsInHandshake::Yes ? IsInHandshakeBit : 0);
	}

	static constexpr uintptr_t IsInHandshakeBit = 1;

	uintptr_t EncodedWord = 0;
};

struct AUTORTFM_DISABLE FIOContextPromise
{
	FIOContextPromise() = default;
};

// Having an IO context means:
//
// - You cannot access the heap.
// - You cannot allocate.
// - You can reacquire heap access (and then you'll have a FRunningContext).
//
// IO contexts are the default for external native code. When we support a public native API, native code will
// run in the IO context.
//
// IO contexts ARE NOT the default for engine code! Engine code is in a running context by default.
struct AUTORTFM_DISABLE FIOContext : FContext
{
	FIOContext(const FIOContext& Other)
		: FContext(Other)
	{
		CheckIOInvariants();
	}

	FIOContext(const FIOContextPromise& Other)
		: FContext(FContextImpl::GetCurrentImpl(), EIsInHandshake::No)
	{
		CheckIOInvariants();
	}

	// Create the context for this thread and run some code in it without heap access. You can only have one
	// context created per thread.
	template <typename TFunc>
	static void Create(AUTORTFM_IMPLICIT_DISABLE const TFunc& Func, EContextHeapRole HeapRole = EContextHeapRole::Mutator)
	{
		FIOContext Context(FContextImpl::ClaimOrAllocateContext(HeapRole), EIsInHandshake::No);
		Func(Context);
		Context.GetImpl()->ReleaseContext();
	}

	template <typename TFunc>
	void AcquireAccess(AUTORTFM_IMPLICIT_DISABLE const TFunc& Func) const;

	// Create the context for this thread, and enable manual stack scanning.
	// Makes sense in places like the UE game thread that manage their own GC marking without conservative stack.
	static FIOContext CreateForManualStackScanning()
	{
		FIOContext Context(FContextImpl::ClaimOrAllocateContext(EContextHeapRole::Mutator), EIsInHandshake::No);
		Context.EnableManualStackScanning();
		return Context;
	}

	void ReleaseForManualStackScanning()
	{
		checkSlow(UsesManualStackScanning());
		GetImpl()->ReleaseContext();
	}

	FRunningContext AcquireAccessForManualStackScanning();

	// Wait until the target context runs the given function. If that context doesn't have access, the action
	// runs immediately and on the calling thread.
	COREUOBJECT_API void PairHandshake(FContext Context, AUTORTFM_IMPLICIT_DISABLE TFunctionRef<void(FHandshakeContext)> HandshakeAction) const;

	// Wait until all currently running contexts run the given function. For contexts that don't have access,
	// the action runs immediately and on the calling thread. Also calls the function for the calling thread.
	//
	// The soft handshake is the basis for the Verse concurrent GC.
	COREUOBJECT_API void SoftHandshake(AUTORTFM_IMPLICIT_DISABLE TFunctionRef<void(FHandshakeContext)> HandshakeAction) const;

	// This is the structured stop-the-world API. Threads are stopped before HandshakeAction runs and resumed
	// after it returns. HandshakeAction is a FHardHandshakeContext, which is a subclass of FIOContext - so you
	// can do anything an IO context can do while inside the handshake, including:
	// - Acquiring access and then doing anything a running context lets you do
	// - Start new threads (which aren't going to be stopped)
	// - Do soft and pair handshakes (stopped threads show up as not having access)
	//
	// Of course, that's super dangerous, since who knows what locks are being held by stopped threads. For sure,
	// you won't want to acquire locks that would be held in a running context while inside a hard handshake.
	//
	// Only one hard handshake can happen at any time. Attempting to hard handshake while one is already
	// happening blocks until that one finishes. That's because hard handshakes use StopTheWorld under the
	// hood, and StopTheWorld grabs a lock.
	//
	// FIXME: We should allow hard handshaking a subset of threads. For example, we want to be able to hard
	// handshake all but the GC threads.
	COREUOBJECT_API void HardHandshake(AUTORTFM_IMPLICIT_DISABLE TFunctionRef<void(FHardHandshakeContext)> HandshakeAction) const;

	// This is the unstructured stop-the-world API. Threads are resumed whenever the FStoppedWorld object dies. It
	// has move semantics, so you can keep it alive by moving it around. Additionally, the FStoppedWorld can tell
	// you about all of the threads that were stopped and it gives you an access context to each of them.
	//
	// The calling thread is not stopped.
	//
	// It's legal to stop the world and then execute anything that an IO context would let you execute,
	// including:
	// - Acquiring access and then doing anything a running context lets you do
	// - Start new threads (which aren't going to be stopped)
	// - Do soft and pair handshakes (stopped threads show up as not having access)
	//
	// Of course, that's super dangerous, since who knows what locks are being held by stopped threads. For sure,
	// you won't want to stop the world and acquire locks that would be held in a running context.
	//
	// Only one thread can stop the world at any time. Hard handshakes use the StopTheWorld mechanism, so if
	// a hard handshake is happening then stop-the-world blocks and vice-versa.
	//
	// FIXME: We should allow stopping just a subset of threads. For example, we want to be able to hard
	// handshake all but the GC threads.
	COREUOBJECT_API FStoppedWorld StopTheWorld() const;

protected:
	FIOContext() = delete;
	FIOContext& operator=(const FIOContext&) = delete;

	void CheckIOInvariants() const
	{
		checkSlow(!GetImpl()->HasAccess());
	}

	void DieIfInvariantsBroken() const;
	void CheckInvariants() const
	{
		CheckBaseInvariants();
		CheckIOInvariants();
	}

	FIOContext(FContextImpl* Impl, EIsInHandshake IsInHandshake)
		: FContext(Impl, IsInHandshake)
	{
		CheckIOInvariants();
	}

private:
	friend struct FRunningContext;

	FIOContext(const FRunningContext& Other);
};

class AUTORTFM_DISABLE FPackageScope
{
	friend struct FAccessContext;

	FContextImpl* Impl;
	VPackage* OldPackage;

	struct FInitializer
	{
		FContextImpl* Impl;
		VPackage* NewPackage;
	};

public:
	FPackageScope(FInitializer Initializer)
		: Impl(Initializer.Impl)
		, OldPackage(Impl->SetCurrentPackage(Initializer.NewPackage))
	{
	}

	FPackageScope(const FPackageScope&) = delete;
	FPackageScope& operator=(const FPackageScope&) = delete;
	FPackageScope(FPackageScope&&) = delete;
	FPackageScope& operator=(FPackageScope&& Other) = delete;

	~FPackageScope() { Impl->SetCurrentPackage(OldPackage); }
};

// Our barriers need to be able to run without being passed an FAccessContext in some cases, like copy constructors and operator=.
struct FAccessContextPromise
{
	FAccessContextPromise() = default;
};

struct FAllocationContextPromise;

// Having an access context means:
//
// - You can access the heap.
// - You cannot allocate.
// - You cannot handshake.
// - You cannot relinquish access.
struct AUTORTFM_DISABLE FAccessContext : FContext
{
	AUTORTFM_ENABLE FAccessContext(const FAccessContext& Other)
		: FContext(Other)
	{
		CheckAccessInvariants();
	}

	AUTORTFM_ENABLE FAccessContext(const FAccessContextPromise& Other)
		: FContext(FContextImpl::GetCurrentImpl(), EIsInHandshake::No)
	{
		CheckAccessInvariants();
	}

	// A promise of an allocation context is also a promise of an access context, e.g. for a TWriteBarrier's barrier.
	AUTORTFM_ENABLE FAccessContext(const FAllocationContextPromise& Other)
		: FContext(FContextImpl::GetCurrentImpl(), EIsInHandshake::No)
	{
		CheckAccessInvariants();
	}

	void StopAllocators() const
	{
		GetImpl()->StopAllocators();
	}

	V_FORCEINLINE void PopStackFramesTo(void* NewSP) const
	{
		GetImpl()->GetStackAllocator().PopTo(NewSP);
	}

	V_FORCEINLINE void* GetStackPointer() const
	{
		return GetImpl()->GetStackAllocator().GetPointer();
	}

	V_FORCEINLINE bool IsStackFramePointer(const void* P) const
	{
		return GetImpl()->GetStackAllocator().Contains(P);
	}

	FMarkStack& GetMarkStack() const
	{
		return GetImpl()->MarkStack;
	}

	void RunWriteBarrier(VCell* Cell) const
	{
		GetImpl()->RunWriteBarrier(Cell);
	}

	void RunWriteBarrierNonNull(VCell* Cell) const
	{
		GetImpl()->RunWriteBarrierNonNull(Cell);
	}

	void RunWriteBarrierNonNullDuringMarking(VCell* Cell) const
	{
		GetImpl()->RunWriteBarrierNonNullDuringMarking(Cell);
	}

	VCell* RunWeakReadBarrier(VCell* Cell) const
	{
		return GetImpl()->RunWeakReadBarrier(Cell);
	}

	VCell* RunWeakReadBarrierUnmarkedWhenActive(VCell* Cell) const
	{
		return GetImpl()->RunWeakReadBarrierUnmarkedWhenActive(Cell);
	}

	void RunAuxWriteBarrier(void* Aux) const
	{
		GetImpl()->RunAuxWriteBarrier(Aux);
	}

	void RunAuxWriteBarrierNonNull(void* Aux) const
	{
		GetImpl()->RunAuxWriteBarrierNonNull(Aux);
	}

	void RunAuxWriteBarrierNonNullDuringMarking(void* Aux) const
	{
		GetImpl()->RunAuxWriteBarrierNonNullDuringMarking(Aux);
	}

	void* RunAuxWeakReadBarrier(void* Aux) const
	{
		return GetImpl()->RunAuxWeakReadBarrier(Aux);
	}

	void* RunAuxWeakReadBarrierUnmarkedWhenActive(void* Aux) const
	{
		return GetImpl()->RunAuxWeakReadBarrierUnmarkedWhenActive(Aux);
	}

	FTransaction* CurrentTransaction() const
	{
		return GetImpl()->CurrentTransaction();
	}

	void SetCurrentTransaction(FTransaction* Transaction) const
	{
		GetImpl()->SetCurrentTransaction(Transaction);
	}

	VTaskGroup* CurrentTaskGroup() const
	{
		return GetImpl()->CurrentTaskGroup();
	}

	void SetCurrentTaskGroup(VTaskGroup* TaskGroup) const
	{
		GetImpl()->SetCurrentTaskGroup(TaskGroup);
	}

	AUTORTFM_ENABLE FNativeFrame* NativeFrame() const
	{
		return GetImpl()->NativeFrame();
	}

	// Run the functor in the same transaction with the given native context stashed in this context
	// TFunctor is ()->T
	template <typename TFunctor>
	auto PushNativeFrame(
		VFailureContext* FailureContext,
		VTask* Task,
		VBatchedRefs* BatchedRefs,
		VValue& EffectToken,
		VNativeProcedure* Callee,
		FOp* CallerPC,
		VFrame* CallerFrame,
		const TFunctor& F)
	{
		return GetImpl()->PushNativeFrame(
			FailureContext,
			Task,
			BatchedRefs,
			EffectToken,
			Callee,
			CallerPC,
			CallerFrame,
			F);
	}

	FInterpreter* PushInterpreter(FInterpreter* CurrentInterpreter)
	{
		FContextImpl* Impl = GetImpl();
		FInterpreter* PreviousInterpreter = Impl->_CurrentInterpreter;
		Impl->_CurrentInterpreter = CurrentInterpreter;
		return PreviousInterpreter;
	}

	void PopInterpreter(FInterpreter* PreviousInterpreter)
	{
		GetImpl()->_CurrentInterpreter = PreviousInterpreter;
	}

	// Called when a native call to C++, via AutoRTFM::Close(), returns a result
	// that is not Executing. This function will handle the failure based on the
	// failure kind.
	COREUOBJECT_API FOpResult HandleAutoRTFMFailure(AutoRTFM::ETransactionStatus TransactionResult);

	// The transaction API, here and in the protected methods below, is defined in VVMTransaction.h.

	bool IsTransactional() const;
	bool IsUnwinding() const;

	// Exit the VM to run native code from a library. There must be a current on-track transaction.
	// Translate the transaction status into an FOpResult.
	template <typename FunctorType, typename FunctorReturnType = decltype(std::declval<FunctorType>()())>
		requires(std::is_same_v<FunctorReturnType, void> || std::is_same_v<FunctorReturnType, FOpResult>)
	[[nodiscard]] FOpResult Close(AUTORTFM_IMPLICIT_ENABLE FunctorType&& Functor);

	// Like Close, but passes through to the functor if there is no current transaction.
	template <typename FunctorType, typename FunctorReturnType = decltype(std::declval<FunctorType>()())>
		requires(std::is_same_v<FunctorReturnType, void> || std::is_same_v<FunctorReturnType, FOpResult>)
	[[nodiscard]] FOpResult CloseIfTransactional(AUTORTFM_IMPLICIT_ENABLE FunctorType&& Functor);

	uint64 GetWriteEpoch()
	{
		return GetImpl()->CurrentWriteEpoch;
	}

	void BumpWriteEpoch()
	{
		GetImpl()->CurrentWriteEpoch++;
	}

	[[nodiscard]] FPackageScope::FInitializer SetCurrentPackage(VPackage* Package)
	{
		return FPackageScope::FInitializer(GetImpl(), Package);
	}

	VPackage* GetCurrentPackage()
	{
		return GetImpl()->GetCurrentPackage();
	}

	void RecordCell(VCell* Cell)
	{
#if WITH_EDITOR
		if (GetImpl()->CurrentPackage)
		{
			GetImpl()->RecordCell(Cell);
		}
#endif
	}

	VPackage* PackageForCell(VCell* Cell)
	{
		return GetImpl()->PackageForCell(Cell);
	}

	void PushImport(FTopLevelAssetPath Path)
	{
		return GetImpl()->PushImport(Path);
	}
	FTopLevelAssetPath PopImport()
	{
		return GetImpl()->PopImport();
	}

protected:
	friend struct FContextImpl;

	// The transaction API, exposed in FAllocationContext and FRunningContext.

	// Write Value to Field, and undo the write on abort.
	// Does not run the write barrier; use SetTransactionally on types like TWriteBarrier instead.
	template <typename T, typename ValueType>
	void WriteTransactionally(T& Field, ValueType&& Value) const;

	template <typename FunctionType>
	void OnCommit(FunctionType&& Function) const;

	template <typename FunctionType>
	void OnAbort(FunctionType&& Function) const;

	FAccessContext() = delete;
	FAccessContext& operator=(const FAccessContext&) = delete;

	AUTORTFM_ENABLE FAccessContext(FContextImpl* Impl, EIsInHandshake IsInHandshake)
		: FContext(Impl, IsInHandshake)
	{
		CheckAccessInvariants();
	}
	AUTORTFM_ENABLE void CheckAccessInvariants() const
	{
		checkSlow(GetImpl()->HasAccess() || IsInHandshake() == EIsInHandshake::Yes);
	}

private:
	COREUOBJECT_API bool IsUnwindingSlow() const;
};

// Engine code that doesn't carry around the context but knows that it's in a running state can use this.
// Sadly, it means that a TLS lookup is required if we really need the context. Code can postpone the context
// lookup by carrying around `FRunningContextPromise`. It's the coercion from the promise to an actual context
// that does the TLS lookup.
struct FRunningContextPromise
{
	FRunningContextPromise() = default;
};

// Having a running context means:
//
// - You can access the heap.
// - You cannot allocate, but you can get yourself an allocation context and then allocate.
// - You can handshake.
// - You can relinquish access.
//
// Running contexts are the default for engine code, so that we only relinquish/acquire heap access around
// blocking operations.
struct AUTORTFM_DISABLE FRunningContext : FAccessContext
{
	using FAccessContext::OnAbort;
	using FAccessContext::OnCommit;
	using FAccessContext::WriteTransactionally;

	AUTORTFM_ENABLE FRunningContext(const FRunningContext& Other)
		: FAccessContext(Other)
	{
		CheckRunningInvariants();
	}

	AUTORTFM_ENABLE FRunningContext(const FRunningContextPromise& Promise)
		: FAccessContext(FContextImpl::GetCurrentImpl(), EIsInHandshake::No)
	{
		CheckRunningInvariants();
	}

	// We don't want RunningContexts to be coerced from AccessContexts, because RunningContexts have higher privilege (they can handshake and allocate via
	// AllocationContexts).
	FRunningContext(const FAccessContext&) = delete;

	// We don't want RunningContexts to be coerced from AllocationContexts, because RunningContexts have higher privilege (they can handshake).
	FRunningContext(const FAllocationContext&) = delete;

	// Create the context for this thread and run some code in it with heap access. You can only have one
	// context created per thread.
	template <typename TFunc>
	static void Create(const TFunc& Func)
	{
		FIOContext::Create([&Func](FIOContext Context) {
			Context.AcquireAccess(Func);
		});
	}

	// Whether this thread has a context with heap access, which is what FRunningContextPromise takes for granted.
	AUTORTFM_ENABLE static bool CurrentThreadHasAccess()
	{
		const FContextImpl* Impl = FContextImpl::GetCurrentImpl();
		return Impl != nullptr && Impl->HasAccess();
	}

	// Runs Func with heap access on the current thread, whether or not it already has a context or access.
	// A thread that blocks on a task using this must block inside RunWithoutAccess.
	template <typename TFunc>
	static void RunWithAccess(AUTORTFM_IMPLICIT_DISABLE const TFunc& Func)
	{
		const FContextImpl* Impl = FContextImpl::GetCurrentImpl();
		if (Impl == nullptr || !Impl->IsInUse())
		{
			Create(Func);
		}
		else if (Impl->HasAccess())
		{
			Func(FRunningContext(FRunningContextPromise{}));
		}
		else if (Impl->UsesManualStackScanning())
		{
			FIOContext Context = FIOContextPromise{};
			FRunningContext RunningContext = Context.AcquireAccessForManualStackScanning();
			Func(RunningContext);
			RunningContext.RelinquishAccessForManualStackScanning();
		}
		else
		{
			FIOContext(FIOContextPromise{}).AcquireAccess(Func);
		}
	}

	// Runs Func without this thread's heap access, restoring it afterwards. Func must not touch the heap.
	// A thread that keeps access while blocked on a task that takes access can deadlock with the garbage collector.
	template <typename TFunc>
	static void RunWithoutAccess(AUTORTFM_IMPLICIT_DISABLE const TFunc& Func)
	{
		if (!CurrentThreadHasAccess())
		{
			Func();
			return;
		}
		FRunningContext RunningContext = FRunningContextPromise{};
		if (RunningContext.UsesManualStackScanning())
		{
			FIOContext Context = RunningContext.RelinquishAccessForManualStackScanning();
			Func();
			Context.AcquireAccessForManualStackScanning();
		}
		else
		{
			RunningContext.RelinquishAccess([&Func](FIOContext) { Func(); });
		}
	}

	template <typename TFunc>
	void RelinquishAccess(const TFunc& Func) const
	{
		CheckInvariants();
		GetImpl()->ExitConservativeStack([this, &Func]() {
			GetImpl()->RelinquishAccess();
			Func(FIOContext(*this));
			GetImpl()->AcquireAccess();
		});
		CheckInvariants();
	}

	FIOContext RelinquishAccessForManualStackScanning()
	{
		checkSlow(UsesManualStackScanning());
		CheckInvariants();
		GetImpl()->RelinquishAccess();
		return FIOContext(*this);
	}

	bool NeedsHandshake() const
	{
		CheckInvariants();
		return GetImpl()->NeedsHandshake();
	}

	template <typename IfDebuggerOrProfilerCallback>
	void CheckForHandshake(IfDebuggerOrProfilerCallback Callback) const
	{
		CheckInvariants();
		GetImpl()->CheckForHandshake(Callback);
	}

	void CheckForHandshake() const
	{
		CheckForHandshake([] {});
	}

	// API for non-mutator threads to request runtime errors
	void ClearRuntimeErrorRequest() { GetImpl()->ClearRuntimeErrorRequest(); }
	ERuntimeDiagnostic GetRequestedRuntimeError() { return GetImpl()->GetRequestedRuntimeError(); }
	bool IsRuntimeErrorRequested() { return GetImpl()->IsRuntimeErrorRequested(); }

	template <typename TFunctor>
	void EnterVM(AUTORTFM_IMPLICIT_DISABLE TFunctor F)
	{
		EnterVM_Internal(EEnterVMMode::Auto, ::MoveTemp(F));
	}

	// Creates a new transaction and ensure a new matching failure context is created to match
	template <typename TFunctor>
	AUTORTFM_ENABLE void TransactThenEnterVM(AUTORTFM_IMPLICIT_DISABLE TFunctor F)
	{
		AutoRTFM::TransactThenOpen([&] {
			EnterVM_Internal(EEnterVMMode::NewTransaction, F);
		});
	}

private:
	friend struct FIOContext;

	// The entry point that all `C++` calls into Verse should go through
	template <typename TFunctor>
	void EnterVM_Internal(EEnterVMMode Mode, TFunctor F);

	AUTORTFM_ENABLE FRunningContext(const FIOContext& Other)
		: FAccessContext(Other.GetImpl(), EIsInHandshake::No)
	{
		CheckRunningInvariants();
	}

protected:
	friend struct FContextImpl;
	friend struct FSamplingProfiler;

	AUTORTFM_ENABLE FRunningContext(FContextImpl* Impl, EIsInHandshake IsInHandshake)
		: FAccessContext(Impl, IsInHandshake)
	{
		CheckRunningInvariants();
	}

	AUTORTFM_ENABLE void CheckRunningInvariants() const
	{
		checkSlow(IsInHandshake() == EIsInHandshake::No);
	}

	void CheckInvariants() const
	{
		CheckBaseInvariants();
		CheckAccessInvariants();
		CheckRunningInvariants();
	}
};

struct FAllocationContextPromise
{
	FAllocationContextPromise() = default;
};

// Having an allocation context means:
//
// - You can access the heap.
// - You can allocate.
// - You cannot handshake.
// - You cannot relinquish access.
//
// It's important to stay in an allocation context from the point where the object is allocated to the point
// where it is fully constructed. So, T::New functions and VCell constructors should always take an allocation
// context!
struct AUTORTFM_DISABLE FAllocationContext : FAccessContext
{
	using FAccessContext::OnAbort;
	using FAccessContext::OnCommit;
	using FAccessContext::WriteTransactionally;

	AUTORTFM_ENABLE FAllocationContext(const FAllocationContext& Other)
		: FAccessContext(Other)
	{
		CheckAllocationInvariants();
	}
	AUTORTFM_ENABLE FAllocationContext(const FRunningContext& Other)
		: FAccessContext(Other)
	{
		CheckAllocationInvariants();
	}

	AUTORTFM_ENABLE FAllocationContext(const FAllocationContextPromise& Promise)
		: FAllocationContext(FContextImpl::GetCurrentImpl(), EIsInHandshake::No)
	{
		CheckAllocationInvariants();
	}

	// We don't want AllocationContexts to be coerced from AccessContexts, because AllocationContexts have higher privilege (they can allocate).
	FAllocationContext(const FAccessContext&) = delete;

	AUTORTFM_ENABLE ~FAllocationContext()
	{
		CheckInvariants();
	}

	// It's preferable to call this instead of using Allocate(FHeap::FastSpace) because it's faster. However, it's not wrong to say
	// Allocate(FHeap::FastSpace).
	std::byte* AllocateFastCell(size_t NumBytes) const
	{
		CheckInvariants();
		return GetImpl()->AllocateFastCell(NumBytes);
	}

	std::byte* TryAllocateFastCell(size_t NumBytes) const
	{
		CheckInvariants();
		return GetImpl()->TryAllocateFastCell(NumBytes);
	}

	std::byte* AllocateAuxCell(size_t NumBytes) const
	{
		CheckInvariants();
		return GetImpl()->AllocateAuxCell(NumBytes);
	}

	std::byte* TryAllocateAuxCell(size_t NumBytes) const
	{
		CheckInvariants();
		return GetImpl()->TryAllocateAuxCell(NumBytes);
	}

	AUTORTFM_DISABLE V_FORCEINLINE void* AllocateStackFrame(size_t NumBytes) const
	{
		CheckInvariants();
		return GetImpl()->GetStackAllocator().Allocate(NumBytes);
	}

	// Special reservation for EmergentTypes where offset fits in 32 bits.
	std::byte* AllocateEmergentType(size_t NumBytes) const
	{
		CheckInvariants();
		return FHeap::EmergentSpace->Allocate(NumBytes);
	}

	std::byte* TryAllocate(FSubspace* Subspace, size_t NumBytes) const
	{
		CheckInvariants();
		return Subspace->TryAllocate(NumBytes);
	}
	std::byte* TryAllocate(FSubspace* Subspace, size_t NumBytes, size_t Alignment) const
	{
		CheckInvariants();
		return Subspace->TryAllocate(NumBytes, Alignment);
	}
	std::byte* Allocate(FSubspace* Subspace, size_t NumBytes) const
	{
		CheckInvariants();
		return Subspace->Allocate(NumBytes);
	}
	std::byte* Allocate(FSubspace* Subspace, size_t NumBytes, size_t Alignment) const
	{
		CheckInvariants();
		return Subspace->Allocate(NumBytes, Alignment);
	}

protected:
	friend struct FAccessContext;
	friend struct FContextImpl;

	AUTORTFM_ENABLE FAllocationContext(FContextImpl* Impl, EIsInHandshake IsInHandshake)
		: FAccessContext(Impl, IsInHandshake)
	{
		CheckAllocationInvariants();
	}

	AUTORTFM_ENABLE void CheckAllocationInvariants() const
	{
		checkSlow(IsInHandshake() == EIsInHandshake::No);
	}

	AUTORTFM_ENABLE void CheckInvariants() const
	{
		CheckBaseInvariants();
		CheckAccessInvariants();
		CheckAllocationInvariants();
	}
};

struct AUTORTFM_DISABLE FHandshakeContext : FAccessContext
{
	FHandshakeContext(const FHandshakeContext& Other) = default;
	COREUOBJECT_API FStopRequest RequestStop() const;

	void MarkConservativeStack() const
	{
		GetImpl()->MarkConservativeStack();
	}

	void MarkReferencedCells() const
	{
		GetImpl()->MarkReferencedCells();
	}

private:
	friend struct FContextImpl;
	FHandshakeContext(FContextImpl* Impl)
		: FAccessContext(Impl, EIsInHandshake::Yes)
	{
	}
};

struct AUTORTFM_DISABLE FStopRequest : FAccessContext
{
	void CancelStop() const
	{
		GetImpl()->CancelStop();
	}

private:
	friend struct FHandshakeContext;
	FStopRequest(FHandshakeContext Context)
		: FAccessContext(Context)
	{
	}
};

inline FIOContext::FIOContext(const FRunningContext& Other)
	: FContext(Other)
{
	checkSlow(!GetImpl()->HasAccess());
}

template <typename TFunc>
void FIOContext::AcquireAccess(const TFunc& Func) const
{
	GetImpl()->AcquireAccess();
	GetImpl()->EnterConservativeStack([this, &Func]() {
		Func(FRunningContext(*this));
	});
	GetImpl()->RelinquishAccess();
}

inline FRunningContext FIOContext::AcquireAccessForManualStackScanning()
{
	checkSlow(UsesManualStackScanning());
	GetImpl()->AcquireAccess();
	return FRunningContext(*this);
}

template <typename TFunctor>
auto FContextImpl::PushNativeFrame(
	VFailureContext* FailureContext,
	VTask* Task,
	VBatchedRefs* BatchedRefs,
	VValue& EffectToken,
	VNativeProcedure* Callee,
	FOp* CallerPC,
	VFrame* CallerFrame,
	const TFunctor& F)
{
	FNativeFrame NativeContext{
		.FailureContext = FailureContext,
		.Task = Task,
		.BatchedRefs = BatchedRefs,
		.EffectToken = EffectToken,
		.Callee = Callee,
		.CallerPC = CallerPC,
		.CallerFrame = CallerFrame,
		.PreviousNativeFrame = _NativeFrame};
	TGuardValue<FNativeFrame*> NativeFrameGuard(_NativeFrame, &NativeContext);
	TGuardValue<FInterpreter*> CurrentInterpreterGuard(_CurrentInterpreter, nullptr);
	ON_SCOPE_EXIT
	{
		EffectToken = NativeContext.EffectToken;
	};
	return F();
}

} // namespace Verse
#endif // WITH_VERSE_VM
