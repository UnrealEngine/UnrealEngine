// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"
#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM/Defines.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{

struct VTask;
struct FAccessContext;
struct VEmergentType;

struct VTaskNativeHook : VCell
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
	void InvokeTransactionally(FAllocationContext Context, VTask* Task)
	{
		TransactionalInvoker(Context, this, Task);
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
	using InvokerType = void (*)(FAllocationContext, VTaskNativeHook*, VTask*);
	using DestructorType = void (*)(VTaskNativeHook*);

	VTaskNativeHook(FAllocationContext Context, InvokerType InInvoker, InvokerType InTransactionalInvoker, DestructorType InDestructor)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, Invoker(InInvoker)
		, TransactionalInvoker(InTransactionalInvoker)
		, Destructor(InDestructor)
	{
	}

	~VTaskNativeHook()
	{
		Destructor(this);
	}

private:
	InvokerType Invoker;
	InvokerType TransactionalInvoker;
	DestructorType Destructor;
};

template <typename FunctorTypeDecayed>
struct TTaskNativeHook : VTaskNativeHook
{
	template <typename FunctorType>
	TTaskNativeHook(FAllocationContext Context, InvokerType InTransactionalInvoker, FunctorType&& InFunc)
		: VTaskNativeHook(Context, Invoker, InTransactionalInvoker, Destructor)
		, Func(EInPlace::InPlace, Forward<FunctorType>(InFunc))
	{
	}

	AUTORTFM_INFER static void Invoker(FAllocationContext Context, VTaskNativeHook* InThis, VTask* Task)
	{
		TTaskNativeHook* This = static_cast<TTaskNativeHook*>(InThis);
		This->Func.GetValue()(Context, Task);
		This->Func.Reset();
	}

	static void Destructor(VTaskNativeHook* This)
	{
		// Destroy only what's not already contained in the base class
		static_cast<TTaskNativeHook*>(This)->Func.~TOptional();
	}

	template <typename FunctorType>
	static TTaskNativeHook& New(FAllocationContext Context, InvokerType TransactionalInvoker, FunctorType&& InFunc)
	{
		std::byte* Allocation = std::is_trivially_destructible_v<FunctorTypeDecayed>
								  ? Context.AllocateFastCell(sizeof(TTaskNativeHook))
								  : Context.Allocate(FHeap::DestructorSpace, sizeof(TTaskNativeHook));

		return *new (Allocation) TTaskNativeHook(Context, TransactionalInvoker, Forward<FunctorType>(InFunc));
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

	using HookType = TTaskNativeHook<FunctorTypeDecayed>;
	auto TransactionalInvoker = [](FAllocationContext Context, VTaskNativeHook* This, VTask* Task) {
		AutoRTFM::ETransactionStatus Status = AutoRTFM::Close([&] { HookType::Invoker(Context, This, Task); });
		V_DIE_UNLESS(Status == AutoRTFM::ETransactionStatus::Executing);
	};
	return HookType::New(Context, TransactionalInvoker, Forward<FunctorType>(Func));
}

template <typename FunctorType, typename FunctorTypeDecayed>
	requires(!TIsTFunction<FunctorTypeDecayed>::Value && std::is_invocable_r_v<void, FunctorTypeDecayed, FAllocationContext, VTask*>)
VTaskNativeHook& VTaskNativeHook::NewOpen(FAllocationContext Context, FunctorType&& Func)
{
	using HookType = TTaskNativeHook<FunctorTypeDecayed>;
	return HookType::New(Context, HookType::Invoker, Forward<FunctorType>(Func));
}

} // namespace Verse

#endif
