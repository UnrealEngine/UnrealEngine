// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Verify that disable_no_sanitize functions do NOT get implicit noinline —
// mode region markers (begin_mode/end_mode) handle the semantics instead,
// allowing these functions to be inlined while preserving correct mode
// information through the optimization pipeline.
// Uses -O1 so that optnone (which implies noinline) is not added to all
// functions, making the attribute meaningful to test.

// With sanitizer: noinline NOT expected (mode markers replace it)
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

// Without sanitizer: noinline NOT expected
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck --check-prefix=NOSANI %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

// Plain function — goes through SetFunctionAttributes.
// CHECK:      @Plain{{.*}} #[[ATTR:[0-9]+]]
// NOSANI:     @Plain{{.*}} #[[NSATTR:[0-9]+]]
extern "C" [[clang::autortfm(autortfm_mode_disable), clang::autortfm_no_sanitize]] void Plain()
{
	AnExternalFunction();
}

// Class template member — goes through SetLLVMFunctionAttributesForDefinition
// re-evaluation when the template definition is instantiated.
template <typename T>
struct [[clang::autortfm(autortfm_mode_disable), clang::autortfm_no_sanitize]] DisabledNoSanitizeClass
{
	void Method() { AnExternalFunction(); }
};

// Explicit instantiation to force codegen without an enabled caller.
template struct DisabledNoSanitizeClass<int>;

// CHECK:          @_ZN{{.*}}DisabledNoSanitizeClass{{.*}}Method{{.*}} #[[ATTR]]
// CHECK-NOT:      attributes #[[ATTR]] = {{.*}}noinline
// NOSANI-NOT:     attributes #[[NSATTR]] = {{.*}}noinline
