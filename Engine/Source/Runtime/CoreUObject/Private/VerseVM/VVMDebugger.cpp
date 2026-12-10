// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

void Debugger::ForEachStackFrame(
	FRunningContext Context,
	FAccessContext Target,
	TFunctionRef<void(const FLocation*, FFrame)> Callback)
{
	VUniqueString& SelfName = VUniqueString::New(Context, "Self");
	Target.WalkCallstack([Context, Callback, &SelfName](VValue Callee, FOp* CurrentOp, VFrame* Frame) {
		if (VProcedure* Procedure = Callee.DynamicCast<VProcedure>())
		{
			VUniqueString& FilePath = *Procedure->FilePath;
			if (FilePath.Num() == 0)
			{
				return false;
			}
			FRegisters Registers;
			VValue SelfValue = Frame->GetRegisters()[FRegisterIndex::SELF].Get(Context);
			V_DIE_IF_MSG(
				SelfValue.IsUninitialized(),
				"`Self` should have been bound by now for methods, and set to `GlobalFalse()` for functions. "
				"This indicates either a codegen issue, or a failure in `CallWithSelf`!");
			if (SelfValue == GlobalFalse())
			{
				Registers.Reserve(Procedure->NumRegisterNames);
			}
			else
			{
				Registers.Reserve(Procedure->NumRegisterNames + 1);
				Registers.Emplace(TWriteBarrier(Context, SelfName), SelfValue);
			}

			uint32 BytecodeOffset = Procedure->BytecodeOffset(*CurrentOp);
			for (FRegisterName *I = Procedure->GetRegisterNamesBegin(), *Last = Procedure->GetRegisterNamesEnd(); I != Last; ++I)
			{
				VValue RegisterValue;
				if (I->LiveRange.Contains(BytecodeOffset))
				{
					RegisterValue = Frame->GetRegisters()[I->Index.Index].Get(Context);
				}
				Registers.Emplace(I->Name, RegisterValue);
			}

			Callback(
				Procedure->GetLocation(*CurrentOp),
				FFrame{Context, *Procedure->Name, FilePath, ::MoveTemp(Registers)});
		}
		else if (VNativeProcedure* NativeProcedure = Callee.DynamicCast<VNativeProcedure>())
		{
			Callback(nullptr, FFrame{Context, *NativeProcedure->Name});
		}
		return false;
	});
}
} // namespace Verse

#endif
