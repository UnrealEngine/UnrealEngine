// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options /EHsc -fepictsan /c -Xclang -emit-llvm /O1 /Fo%t.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.ll

// RUN: clang-cl %windows_options /EHsc -fepictsan /c /O1 /FA /Fa%t.s /Fo%t.obj %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.s --check-prefix=ASM

// RUN: clang-cl %windows_options /EHsc -fepictsan -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_rtfm.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_rtfm.ll --check-prefix=RTFM

// Tests that an instrumentation call the EpicTSAN pass inserts inside a Windows
// exception-handling funclet carries the "funclet" operand bundle naming the pad
// it sits in.
//
// WinEHPrepare uses that bundle to decide whether a call really belongs to the
// funclet it is laid out in. A call without one is taken to belong somewhere
// else, and removeImplausibleInstructions replaces it, plus every instruction
// after it in the block, with unreachable. The cleanup body and its cleanupret
// both disappear, so the funclet becomes a bare prologue that falls through into
// whichever function the linker places next. That runs a second prologue on top
// of the first, which leaves the stack misaligned by eight bytes, and the next
// aligned SSE spill in any callee faults.
//
// This is Windows only. Itanium EH uses landing pads rather than funclets, so
// there is no bundle to carry and nothing to get wrong.

// C++ linkage, so /EHsc does not assume it is nothrow and the call sites below
// become invokes with a cleanup on the unwind edge.
void MayThrow();

struct FScope
{
	FScope(int* Counter) : Counter{Counter} { *Counter += 1; }
	~FScope() { *Counter -= 1; }
	int* Counter;
};

// A destructor inlined into a cleanup pad. Its load and store are instrumented,
// and both calls sit inside the funclet.
// CHECK-LABEL: define {{.*}} @ScopeThenMayThrow(
// CHECK:         %[[CLEANUP:[0-9]+]] = cleanuppad within none []
// CHECK:         call void @__Instrument_Load(
// CHECK-SAME:        [ "funclet"(token %[[CLEANUP]]) ]
// CHECK:         call void @__Instrument_Store(
// CHECK-SAME:        [ "funclet"(token %[[CLEANUP]]) ]
// CHECK:         cleanupret from %[[CLEANUP]] unwind to caller

// The funclet must keep its body and still return. Without the bundle the
// prologue is followed immediately by the end of the funclet, so the ASM-NOT
// directives below catch the fall-through even if the IR shape changes.
// ASM-LABEL: "?dtor${{[0-9]+}}@?0?ScopeThenMayThrow@4HA":
// ASM:         .seh_endprologue
// ASM-NOT:     .seh_endproc
// ASM:         call __Instrument_Load
// ASM-NOT:     .seh_endproc
// ASM:         ret

// The closed clone AutoRTFM produces gets instrumented as well, and is the shape
// that crashed AutoRTFMTestsWithExceptions under AutoRTFMSan + EpicTSAN.
// RTFM-LABEL: define {{.*}} @__RTFM.ScopeThenMayThrow(
// RTFM:        %[[RTFMCLEANUP:[0-9]+]] = cleanuppad within none []
// RTFM:        call void @__Instrument_Load(
// RTFM-SAME:       [ "funclet"(token %[[RTFMCLEANUP]]) ]
// RTFM:        call void @__Instrument_Store(
// RTFM-SAME:       [ "funclet"(token %[[RTFMCLEANUP]]) ]
// RTFM:        cleanupret from %[[RTFMCLEANUP]] unwind to caller
extern "C" void ScopeThenMayThrow(int* Counter)
{
	FScope Scope{Counter};
	MayThrow();
}

// A catch handler is a funclet too, so a store instrumented inside one needs the
// same bundle, naming the catchpad rather than a cleanuppad.
// CHECK-LABEL: define {{.*}} @CatchThenWrite(
// CHECK:         %[[CATCH:[0-9]+]] = catchpad within
// CHECK:         call void @__Instrument_Store(
// CHECK-SAME:        [ "funclet"(token %[[CATCH]]) ]
// CHECK:         catchret from %[[CATCH]]
extern "C" void CatchThenWrite(int* Counter)
{
	try
	{
		MayThrow();
	}
	catch (...)
	{
		*Counter = 42;
	}
}
