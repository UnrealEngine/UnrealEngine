// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseVM/Inline/VVMEnterVMInline.h"
#include "VerseVM/VVMArray.h"
#include "VerseVM/VVMBytecodeEmitter.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMClass.h"
#include "VerseVM/VVMFunction.h"
#include "VerseVM/VVMOpResult.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseVM/VVMVerseStruct.h"

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

namespace Verse
{
template <typename TContext>
VUniqueString& EmptyString(TContext&& Context)
{
	return VUniqueString::New(::Forward<TContext>(Context), "");
}

struct AUTORTFM_DISABLE FEmptyLocationOpEmitter : FOpEmitter
{
	FEmptyLocationOpEmitter(FAllocationContext Context, uint32 NumPositionalParameters, uint32 NumNamedParameters)
		: FOpEmitter(Context, EmptyString(Context), EmptyString(Context), /*Package*/ nullptr, /*bCanAccessEpicInternal*/ false, NumPositionalParameters, NumNamedParameters)
	{
	}

#define VISIT_OP(Name)                                                                   \
	using FOpEmitter::Name;                                                              \
	template <typename... ArgumentTypes>                                                 \
	int32 Name(ArgumentTypes&&... Arguments)                                             \
	{                                                                                    \
		return EmitOp<FOp##Name>(EmptyLocation(), Forward<ArgumentTypes>(Arguments)...); \
	}
	VERSE_ENUM_OPS(VISIT_OP)
#undef VISIT_OP

	using FOpEmitter::Fail;

	int32 Fail()
	{
		return Fail(EmptyLocation());
	}

	using FOpEmitter::AllocateRegister;

	FRegisterIndex AllocateRegister()
	{
		return AllocateRegister(EmptyLocation());
	}
};

AUTORTFM_DISABLE inline VFunction& MakeFunction(FRunningContext Context, FOpEmitter& Emitter)
{
	VProcedure& Procedure = Emitter.MakeProcedure(Context);
	return VFunction::New(Context, Procedure, GlobalFalse());
}

// Make a class in its own package, with a constructor that returns false.
// Pass a native struct to make a struct with a native representation.
AUTORTFM_DISABLE inline VClass& MakeTestClass(FRunningContext Context, const TArray<VArchetype::VEntry>& Fields, UVerseStruct* NativeStruct = nullptr)
{
	FEmptyLocationOpEmitter Constructor(Context, 0, 0);
	Constructor.Return(Constructor.AllocateConstant(GlobalFalse()));
	VProcedure& Body = Constructor.MakeProcedure(Context);
	VPackage& Package = VPackage::New(Context, VUniqueString::New(Context, ""), VUniqueString::New(Context, ""), 0);
	VArchetype& Archetype = VArchetype::New(Context, VValue(), Fields);
	return VClass::New(Context, &Package, &VArray::New(Context, ""), &VArray::New(Context, "cache_test"),
		nullptr, nullptr, NativeStruct ? VValue(NativeStruct) : VValue(), false,
		NativeStruct ? VClass::EKind::Struct : VClass::EKind::Class,
		NativeStruct ? VClass::EFlags::NativeRepresentation : VClass::EFlags::None, VClass::EExtraFlags::None, {}, Archetype, Body,
		CVarUObjectLeniency.GetValueOnAnyThread() ? nullptr : &Body);
}

template <typename... ArgTypes>
static Verse::FOpResult TransactThenInvoke(FRunningContext Context, Verse::VFunction& Function, VValue Argument, TWriteBarrier<VUniqueString>* NamedArg = nullptr)
{
	Verse::FOpResult Result{Verse::FOpResult::Error};
	Context.EnterVM([&] {
		Result = Function.Invoke(Context, Argument, NamedArg);
	});
	return Result;
}

template <typename... ArgTypes>
static Verse::FOpResult TransactThenInvoke(FRunningContext Context, Verse::VFunction& Function, VFunction::Args&& Arguments, TArrayView<TWriteBarrier<VUniqueString>> NamedArgs = {}, TArrayView<VValue> NamedArgVals = {})
{
	Verse::FOpResult Result{Verse::FOpResult::Error};
	Context.EnterVM([&] {
		Result = Function.Invoke(Context, MoveTemp(Arguments), NamedArgs, NamedArgVals);
	});
	return Result;
}

// Records the diagnostics passed to FContext::RaiseVerseRuntimeError while in scope and verifies,
// on destruction, that the list matches and is in order. The expectation is always spelled
// out, including when a scope is expected to raise nothing:
//
//     FScopedRuntimeErrorRecorder Recorder{};                                     // raises nothing
//     FScopedRuntimeErrorRecorder Recorder{ERuntimeDiagnostic::ErrRuntime_Foo};   // raises Foo, once
//
// We also save the runtime error text in a separate Messages array which tests can reference.
//
// These do not nest. FSolarisModule uses this bind point as well for producing formatted runtime
// error messages, so we chain-call to it after recording -- which means an inner recorder's
// diagnostics would be recorded by an enclosing one too.
struct FScopedRuntimeErrorRecorder
{
	TArray<ERuntimeDiagnostic> Raised;

	// The messages associated with each raised runtime error.
	// Message text is not enforced by this class, but it's available for tests to reference.
	TArray<FString> Messages;

	explicit FScopedRuntimeErrorRecorder(std::initializer_list<ERuntimeDiagnostic> InExpected)
		: Expected(InExpected)
		, Previous(FVerseRuntimeErrorDelegates::RuntimeErrorTextProvider)
	{
		FVerseRuntimeErrorDelegates::RuntimeErrorTextProvider.BindLambda(
			[this](const ERuntimeDiagnostic Diagnostic, const FText& MessageText, const FString& Callstack) {
				Raised.Add(Diagnostic);
				Messages.Add(MessageText.ToString());
				return Previous.IsBound() ? Previous.Execute(Diagnostic, MessageText, Callstack) : FString();
			});
	}

	~FScopedRuntimeErrorRecorder()
	{
		FVerseRuntimeErrorDelegates::RuntimeErrorTextProvider = Previous;

		// Fail if the runtime error expectations did not match reality.
		checkf(Raised == Expected, TEXT("Raised [%ls], expected [%ls]"), *Describe(Raised), *Describe(Expected));
	}

	FScopedRuntimeErrorRecorder(const FScopedRuntimeErrorRecorder&) = delete;
	FScopedRuntimeErrorRecorder& operator=(const FScopedRuntimeErrorRecorder&) = delete;

private:
	static FString Describe(const TArray<ERuntimeDiagnostic>& Diagnostics)
	{
		return FString::JoinBy(Diagnostics, TEXT(", "), [](const ERuntimeDiagnostic Diagnostic) -> FString {
			return GetRuntimeDiagnosticInfo(Diagnostic).Name;
		});
	}

	TArray<ERuntimeDiagnostic> Expected;
	FVerseRuntimeErrorTextProvider Previous;
};

// Enables the FrankenGC, calls Callback with a FRunningContext then re-disables
// the FrankenGC.
template <typename CallbackFn>
static void WithRunningContextAndFrankenGC(const CallbackFn& Callback)
{
	// Enable Franken GC just for these tests. This mirrors FHeap::Initialize.
	{
		check(!UE::GC::IsFrankenGCEnabled());
		FIOContext IOContext = FIOContext::CreateForManualStackScanning();
		IOContext.AcquireAccessForManualStackScanning();
		UE::GC::EnableFrankenGCMode(true);
	}

	FRunningContext RunningContext{FRunningContextPromise{}};
	Callback(RunningContext);

	// Re-disable FrankenGC and release the context for other tests to run.
	{
		check(UE::GC::IsFrankenGCEnabled());
		UE::GC::EnableFrankenGCMode(false);
		FIOContext IOContext = RunningContext.RelinquishAccessForManualStackScanning();
		IOContext.ReleaseForManualStackScanning();
	}
}

} // namespace Verse
#endif
