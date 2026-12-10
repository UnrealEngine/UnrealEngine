// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"
#include "VerseVM/VVMOpResult.h"
#include "VerseVM/VVMTransaction.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{

struct VTask;
struct FAccessContext;
struct VEmergentType;

struct AUTORTFM_DISABLE VTaskNativeHook : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	// If desired, this can point to the hook added after this one
	TWriteBarrier<VTaskNativeHook> Next;

	// The lambda can be mutable, therefore invocation is not const
	void Invoke(FAllocationContext Context, VTask* Task)
	{
		Invoker(Context, this, Task);
	}
	FOpResult::EKind InvokeTransactionally(FAllocationContext Context, VTask* Task)
	{
		return TransactionalInvoker(Context, this, Task);
	}

	// WARNING 1: The destructor of the lambda passed in must be thread safe since it can be invoked on the GC thread
	// WARNING 2: Any VCells or UObjects captured by the lambda will not be visited during GC
	template <typename FunctorType, typename FunctorTypeDecayed = std::decay_t<FunctorType>>
		requires(!TIsTFunction<FunctorTypeDecayed>::Value && std::is_invocable_r_v<void, FunctorTypeDecayed, FAllocationContext, VTask*>)
	static VTaskNativeHook& New(FAllocationContext Context, AUTORTFM_IMPLICIT_ENABLE FunctorType&& Func);

	template <typename FunctorType, typename FunctorTypeDecayed = std::decay_t<FunctorType>>
		requires(!TIsTFunction<FunctorTypeDecayed>::Value && std::is_invocable_r_v<void, FunctorTypeDecayed, FAllocationContext, VTask*>)
	static VTaskNativeHook& NewOpen(FAllocationContext Context, AUTORTFM_IMPLICIT_DISABLE FunctorType&& Func);

protected:
	using InvokerType = FOpResult::EKind (*)(FAllocationContext, VTaskNativeHook*, VTask*);
	using DestructorType = void (*)(VTaskNativeHook*);

	VTaskNativeHook(FAllocationContext Context)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, Invoker([](FAllocationContext, VTaskNativeHook*, VTask*) -> FOpResult::EKind { VERSE_UNREACHABLE(); })
		, TransactionalInvoker([](FAllocationContext, VTaskNativeHook*, VTask*) -> FOpResult::EKind { VERSE_UNREACHABLE(); })
		, Destructor([](VTaskNativeHook*) {})
	{
	}

	~VTaskNativeHook()
	{
		Destructor(this);
	}

	InvokerType Invoker;
	InvokerType TransactionalInvoker;
	DestructorType Destructor;
};

template <typename FunctorTypeDecayed, bool bTransactional>
struct TTaskNativeHook : VTaskNativeHook
{
	template <typename FunctorType>
	AUTORTFM_DISABLE TTaskNativeHook(FAllocationContext Context, FunctorType&& InFunc)
		: VTaskNativeHook(Context)
		, Func(EInPlace::InPlace, Forward<FunctorType>(InFunc))
	{
		// Under AutoRTFM, the caller constructs the functor (e.g. copying captured TSharedPtrs)
		// in the closed, so aborting rolls back that construction and GC must not run DestructorImpl
		// (SOL-9194). Without AutoRTFM, the functor's construction is not rolled back, so DestructorImpl
		// must remain installed for GC to destroy Func.
		if constexpr (bTransactional)
		{
			AutoRTFM::RecordOpenWrite(&Invoker);
			AutoRTFM::RecordOpenWrite(&TransactionalInvoker);
			AutoRTFM::RecordOpenWrite(&Destructor);
		}
		Invoker = &InvokerImpl;
		TransactionalInvoker = &TransactionalInvokerImpl;
		Destructor = &DestructorImpl;
	}

	static FOpResult::EKind InvokerImpl(FAllocationContext Context, VTaskNativeHook* InThis, VTask* Task)
	{
		TTaskNativeHook* This = static_cast<TTaskNativeHook*>(InThis);
		This->Func.GetValue()(Context, Task);
		This->Func.Reset();
		return FOpResult::Return;
	}

	AUTORTFM_DISABLE static FOpResult::EKind TransactionalInvokerImpl(FAllocationContext Context, VTaskNativeHook* InThis, VTask* Task)
	{
		TTaskNativeHook* This = static_cast<TTaskNativeHook*>(InThis);
		FOpResult Result = Context.Close([&] { This->Func.GetValue()(Context, Task); });
		if (Result.IsError())
		{
			return FOpResult::Error;
		}

		// Native awaits and defers should only use cascading aborts.
		V_DIE_UNLESS(Result.IsReturn());
		Context.OnCommit([This]() { This->Func.Reset(); });
		return FOpResult::Return;
	}

	static void DestructorImpl(VTaskNativeHook* This)
	{
		// Destroy only what's not already contained in the base class
		static_cast<TTaskNativeHook*>(This)->Func.~TOptional();
	}

	template <typename FunctorType>
	AUTORTFM_DISABLE static TTaskNativeHook& New(FAllocationContext Context, FunctorType&& InFunc)
	{
		std::byte* Allocation = std::is_trivially_destructible_v<FunctorTypeDecayed>
								  ? Context.AllocateFastCell(sizeof(TTaskNativeHook))
								  : Context.Allocate(FHeap::DestructorSpace, sizeof(TTaskNativeHook));

		return *new (Allocation) TTaskNativeHook(Context, Forward<FunctorType>(InFunc));
	}

	TOptional<FunctorTypeDecayed> Func;
};

template <typename FunctorType, typename FunctorTypeDecayed>
	requires(!TIsTFunction<FunctorTypeDecayed>::Value && std::is_invocable_r_v<void, FunctorTypeDecayed, FAllocationContext, VTask*>)
VTaskNativeHook& VTaskNativeHook::New(FAllocationContext Context, FunctorType&& Func)
{
#if UE_AUTORTFM_ENABLED
	static constexpr autortfm_mode FunctorTypeAutoRTFMMode = AutoRTFM::CallMode<FunctorType, FAllocationContext, VTask*>;
	static_assert(!AutoRTFM::IsDisabled(FunctorTypeAutoRTFMMode), "FunctorType must not be AutoRTFM-disabled");
#endif

	return TTaskNativeHook<FunctorTypeDecayed, /*bTransactional*/ true>::New(Context, Forward<FunctorType>(Func));
}

template <typename FunctorType, typename FunctorTypeDecayed>
	requires(!TIsTFunction<FunctorTypeDecayed>::Value && std::is_invocable_r_v<void, FunctorTypeDecayed, FAllocationContext, VTask*>)
VTaskNativeHook& VTaskNativeHook::NewOpen(FAllocationContext Context, FunctorType&& Func)
{
	struct FOpenFunctor
	{
		FunctorTypeDecayed Func;
		AUTORTFM_OPEN void operator()(FAllocationContext Context, VTask* Task)
		{
			Func(Context, Task);
		}
	};
	return TTaskNativeHook<FOpenFunctor, /*bTransactional*/ false>::New(Context, FOpenFunctor(Forward<FunctorType>(Func)));
}

} // namespace Verse

#endif
