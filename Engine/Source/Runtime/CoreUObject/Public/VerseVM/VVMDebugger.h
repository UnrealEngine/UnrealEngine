// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM/Defines.h"
#include "Delegates/Delegate.h"
#include "Templates/Function.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMLocation.h"
#include "VerseVM/VVMUniqueString.h"
#include "VerseVM/VVMValue.h"

namespace Verse
{
struct FOp;
struct VFrame;
struct VProcedure;

// Disabled, like the VM types it's called with, since it's only called from open code.
struct AUTORTFM_DISABLE FDebugger
{
	virtual ~FDebugger() = default;
	virtual void Notify(FRunningContext, const FOp&, VFrame&, VTask&) = 0;
	// Called when an interpreter returns, since no `Notify` follows the frames it popped.  Interpreters nest, so others
	// may still be running further up the native stack.
	virtual void NotifyExitInterpreter(FRunningContext) = 0;
	virtual bool IsAttached() = 0;

	// Adds each line of the procedure's code.  Called by `AddProcedure`, and by debuggers for each procedure from
	// `ForEachProcedure`.  May be called from any thread, including from `ForEachProcedure`, with its lock held.
	virtual void AddLocations(VProcedure&) = 0;
};

COREUOBJECT_API FDebugger* GetDebugger();

COREUOBJECT_API void SetDebugger(FDebugger*);

namespace Debugger
{
// Adds a procedure once it's complete, having been generated or deserialized, and adds its locations to the debugger if
// one is set.  May be called from any thread.
AUTORTFM_DISABLE COREUOBJECT_API void AddProcedure(VProcedure&);

// Calls `Functor` with each live procedure added, while holding the lock that `AddProcedure` takes.  A debugger set
// before calling it therefore either finds each procedure here, or is given its locations by `AddProcedure`.
AUTORTFM_DISABLE COREUOBJECT_API void ForEachProcedure(FAccessContext, TFunctionRef<void(VProcedure&)> Functor);

COREUOBJECT_API TMulticastDelegateRegistration<void()>& OnAttached();

COREUOBJECT_API TMulticastDelegateRegistration<void()>& OnDetached();

// Broadcasts `OnAttached` on the game thread.
COREUOBJECT_API void BroadcastAttached();

// Broadcasts `OnDetached` on the game thread.
COREUOBJECT_API void BroadcastDetached();

using FRegisters = TArray<TTuple<TWriteBarrier<VUniqueString>, VValue>>;

struct AUTORTFM_DISABLE FFrame
{
	AUTORTFM_DISABLE explicit FFrame(FAccessContext Context, VUniqueString& Name)
		: Name{Context, &Name}
	{
	}

	AUTORTFM_DISABLE explicit FFrame(FAccessContext Context, VUniqueString& Name, VUniqueString& FilePath, FRegisters Registers)
		: Name{Context, &Name}
		, FilePath{Context, &FilePath}
		, Registers{::MoveTemp(Registers)}
	{
	}

	template <typename TVisitor>
	friend void Visit(TVisitor& Visitor, FFrame& Value)
	{
		Visitor.Visit(Value.Name, TEXT("Name"));
		Visitor.Visit(Value.FilePath, TEXT("FilePath"));
		Visitor.Visit(Value.Registers, TEXT("Registers"));
	}

	TWriteBarrier<VUniqueString> Name;
	TWriteBarrier<VUniqueString> FilePath;
	FRegisters Registers;
};

AUTORTFM_DISABLE COREUOBJECT_API void ForEachStackFrame(
	FRunningContext Context,
	FAccessContext Target,
	AUTORTFM_IMPLICIT_DISABLE TFunctionRef<void(const FLocation*, FFrame)>);
} // namespace Debugger
} // namespace Verse

#endif
