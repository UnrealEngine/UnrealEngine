// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMDebugger.h"
#include "Async/Async.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "VerseVM/Inline/VVMContextImplInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMFalse.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMGlobalHeapCensusRoot.h"
#include "VerseVM/VVMHeap.h"
#include "VerseVM/VVMLazyInitialized.h"
#include "VerseVM/VVMLog.h"
#include "VerseVM/VVMNativeProcedure.h"
#include "VerseVM/VVMProcedure.h"

#include <atomic>

static std::atomic<Verse::FDebugger*> GDebugger{nullptr};

// Every procedure added by `AddProcedure` so that a debugger set later can find them.  Weak, and pruned during census.
struct AUTORTFM_DISABLE FProcedures : Verse::FGlobalHeapCensusRoot
{
	void ConductCensus() override
	{
		UE::TUniqueLock Lock(Mutex);
		WeakProcedures.RemoveAll([](Verse::VProcedure* Procedure) { return !Verse::FHeap::IsMarked(Procedure); });
	}

	UE::FMutex Mutex;
	TArray<Verse::VProcedure*> WeakProcedures;
};

static Verse::TLazyInitialized<FProcedures> GProcedures;

Verse::FDebugger* Verse::GetDebugger()
{
	return GDebugger.load(std::memory_order_acquire);
}

void Verse::SetDebugger(FDebugger* Arg)
{
	GDebugger.store(Arg, std::memory_order_release);
}

void Verse::Debugger::AddProcedure(VProcedure& Procedure)
{
	{
		UE::TUniqueLock Lock(GProcedures->Mutex);
		GProcedures->WeakProcedures.Add(&Procedure);
	}
	// After adding it, so that a debugger set meanwhile either finds it in `ForEachProcedure` or is given its locations
	// here.  If the debugger is set between adding it and checking, both happen, which is harmless, since debuggers
	// ignore locations they already have.
	if (FDebugger* Debugger = GetDebugger())
	{
		Debugger->AddLocations(Procedure);
	}
}

void Verse::Debugger::ForEachProcedure(FAccessContext Context, TFunctionRef<void(VProcedure&)> Functor)
{
	UE::TUniqueLock Lock(GProcedures->Mutex);
	for (VProcedure* Element : GProcedures->WeakProcedures)
	{
		if (VProcedure* Procedure = static_cast<VProcedure*>(Context.RunWeakReadBarrier(Element)))
		{
			Functor(*Procedure);
		}
	}
}

static FSimpleMulticastDelegate& DebuggerAttachedDelegate()
{
	static FSimpleMulticastDelegate Delegate;
	return Delegate;
}

static FSimpleMulticastDelegate& DebuggerDetachedDelegate()
{
	static FSimpleMulticastDelegate Delegate;
	return Delegate;
}

TMulticastDelegateRegistration<void()>& Verse::Debugger::OnAttached()
{
	return DebuggerAttachedDelegate();
}

TMulticastDelegateRegistration<void()>& Verse::Debugger::OnDetached()
{
	return DebuggerDetachedDelegate();
}

void Verse::Debugger::BroadcastAttached()
{
	AsyncTask(ENamedThreads::GameThread, [] {
		DebuggerAttachedDelegate().Broadcast();
	});
}

void Verse::Debugger::BroadcastDetached()
{
	AsyncTask(ENamedThreads::GameThread, [] {
		DebuggerDetachedDelegate().Broadcast();
	});
}

namespace Verse
{

static bool IsFalse(VValue Arg)
{
	return Arg.IsCell() && &Arg.AsCell() == &GlobalFalse();
}

void Debugger::ForEachStackFrame(
	FRunningContext Context,
	const FOp* InPC,
	VFrame* InFrame,
	VTask* InTask,
	const FNativeFrame* NativeFrame,
	TFunctionRef<void(const FLocation*, FFrame)> Callback)
{
	checkf(NativeFrame, TEXT("ForEachStackFrame requires a non-null NativeFrame"));

	// The PC, Frame and Task must travel together--all three must be either populated or null.
	check(!!InPC == !!InFrame && !!InPC == !!InTask);

	TWriteBarrier<VUniqueString> SelfName{Context, VUniqueString::New(Context, "Self")};

	auto OnVFrame = [Context, Callback, &SelfName](const FOp* CurrentOp, VFrame* Frame) {
		VUniqueString& FilePath = *Frame->Procedure->FilePath;
		if (FilePath.Num() == 0)
		{
			return false;
		}
		FRegisters Registers;
		VValue SelfValue = Frame->Registers[FRegisterIndex::SELF].Get(Context);
		V_DIE_IF_MSG(
			SelfValue.IsUninitialized(),
			"`Self` should have been bound by now for methods, and set to `GlobalFalse()` for functions. "
			"This indicates either a codegen issue, or a failure in `CallWithSelf`!");
		if (IsFalse(SelfValue))
		{
			Registers.Reserve(Frame->Procedure->NumRegisterNames);
		}
		else
		{
			Registers.Reserve(Frame->Procedure->NumRegisterNames + 1);
			Registers.Emplace(SelfName, Frame->Registers[FRegisterIndex::SELF].Get(Context));
		}

		uint32 BytecodeOffset = Frame->Procedure->BytecodeOffset(*CurrentOp);
		for (FRegisterName *I = Frame->Procedure->GetRegisterNamesBegin(), *Last = Frame->Procedure->GetRegisterNamesEnd(); I != Last; ++I)
		{
			VValue RegisterValue;
			if (I->LiveRange.Contains(BytecodeOffset))
			{
				RegisterValue = Frame->Registers[I->Index.Index].Get(Context);
			}
			Registers.Emplace(I->Name, RegisterValue);
		}

		Callback(
			Frame->Procedure->GetLocation(*CurrentOp),
			FFrame{Context, *Frame->Procedure->Name, FilePath, ::MoveTemp(Registers)});
		return false;
	};

	auto OnNativeFrame = [Context, Callback](const FNativeFrame* NF) {
		if (const VNativeProcedure* Callee = NF->Callee)
		{
			Callback(nullptr, FFrame{Context, *Callee->Name});
		}
		return false;
	};

	NativeFrame->WalkCallstackFrames(InPC, InFrame, InTask, OnVFrame, OnNativeFrame);
}
} // namespace Verse

#endif
