// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O2 -S -emit-llvm -o %t_lin64.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_lin64.ll --check-prefix=CALLER
// RUN: FileCheck %s %filecheck_options --input-file=%t_lin64.ll --check-prefix=CALLEE
// RUN: FileCheck %s %filecheck_options --input-file=%t_lin64.ll --check-prefix=NOLOOKUP
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O2 -S -emit-llvm -o %t_linaarch.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_linaarch.ll --check-prefix=CALLER
// RUN: FileCheck %s %filecheck_options --input-file=%t_linaarch.ll --check-prefix=CALLEE
// RUN: FileCheck %s %filecheck_options --input-file=%t_linaarch.ll --check-prefix=NOLOOKUP
// RUN: clang-cl %windows_options -fautortfm /clang:-O2 /c -Xclang -emit-llvm /Fo%t_win.bc %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.bc --check-prefix=CALLER
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.bc --check-prefix=CALLEE
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.bc --check-prefix=NOLOOKUP

// An `if (autortfm_is_closed())` guard that reaches this function by being
// inlined out of an open-mode callee is not a closed-context guard. The call
// site of that callee carries begin_mode(open) / end_mode(open) markers, so
// PostProcessAutoRTFMCalls folds the inlined query to false in the closed clone
// as well, and the code the guard appears to protect runs in the closed clone
// like any other code. Such a guard must therefore not mark the blocks that
// follow it as open-only, because doing so tells the cloner that a callee
// reached only from those blocks needs no closed variant, and the closed call
// site then falls back to a run-time lookup that can never resolve.
//
// This is the shape UE::FTransactionallySafeMutex has. FState::MutexLock() is
// open mode and forwards to UE::FMutex::Lock(), which opens with
// UE_AUTORTFM_REPORT_HAZARD_IF_CLOSED(Mutex), and the lock path goes on to call
// SetTransactionallyLockedAndRegisterHandlers(). The hazard reporter is
// [[noreturn]], which is what leaves the code after the inlined guard dominated
// by the not-closed edge.

#include "AutoRTFM.h"

// Stands in for AutoRTFM::ForTheRuntime::ReportAutoRTFMHazard, which reports the
// hazard and terminates the process.
extern "C" [[noreturn]] AUTORTFM_OPEN void Report();

// Stands in for UE::FMutex::Lock. This is an ordinary enable-mode function; it
// is the caller below that is open mode.
extern "C" inline void HazardGuardedLock(bool* Locked)
{
	if (autortfm_is_closed())
	{
		Report();
	}

	*Locked = true;
}

// Stands in for FState::MutexLock, whose body is inlined into its enable-mode
// caller and carries the guard along with it.
extern "C" AUTORTFM_OPEN inline void OpenLock(bool* Locked)
{
	HazardGuardedLock(Locked);
}

// Stands in for SetTransactionallyLockedAndRegisterHandlers. Closed code reaches
// it after the inlined guard, so it needs a closed variant. noinline keeps the
// call site intact so the cloning decision is observable.
extern "C" inline void __attribute__((noinline)) RegisterHandlers(bool* Registered)
{
	*Registered = true;
}

// Stands in for FTransactionallySafeMutex::LockTransactionally.
extern "C" void Lock(bool* Locked, bool* Registered)
{
	OpenLock(Locked);
	RegisterHandlers(Registered);
}

// The closed clone of the caller calls the callee's closed variant directly.
// CALLER-LABEL: define{{[^@]+}}@__RTFM.Lock(
// CALLER:         call void @__RTFM.RegisterHandlers(

// The callee's closed variant is emitted.
// CALLEE: define{{[^@]+}}@__RTFM.RegisterHandlers(

// No run-time lookup is generated, for the callee or for anything else here.
// NOLOOKUP-NOT: __RTFM.$lookup
