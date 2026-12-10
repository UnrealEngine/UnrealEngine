// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that destructors during exception unwinding execute with the correct
// mode. The end_mode cleanup runs AFTER inner destructors (RAII ordering).

// RUN: clang++ -fautortfm -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void MayThrow();
extern "C" void DtorCallback();

struct Guard
{
	~Guard() { DtorCallback(); }
};

// --------------------------------------------------------------------------
// Test 1: Destructor inside open + no-sanitize body.
// RAII ordering ensures DtorCallback runs before enable_sanitizer.
// --------------------------------------------------------------------------

[[clang::autortfm(autortfm_mode_open), clang::autortfm_no_sanitize, clang::noinline]]
void OpenNoSanitizeWithDtor()
{
	Guard g;
	MayThrow();
}

// CHECK-LABEL:  define {{.*}}OpenNoSanitizeWithDtor
// CHECK:        call ptr @autortfm_disable_sanitizer()
// CHECK:        invoke void @MayThrow()
//
// Normal path: destructor, then enable_sanitizer.
// CHECK:        DtorCallback
// CHECK:        call void @autortfm_enable_sanitizer(ptr
// CHECK:        ret void
//
// Unwind cleanup: destructor first (inside mode region), then
// enable_sanitizer (exiting mode region), then resume.
// CHECK:        landingpad
// CHECK:        DtorCallback
// CHECK:        call void @autortfm_enable_sanitizer(ptr
// CHECK:        resume

// --------------------------------------------------------------------------
// Test 2: Destructor inside open body.
// Same RAII ordering, but no sanitizer disable/enable.
// --------------------------------------------------------------------------

[[clang::autortfm(autortfm_mode_open), clang::noinline]]
void OpenWithDtor()
{
	Guard g;
	MayThrow();
}

// CHECK-LABEL:  define {{.*}}OpenWithDtor
// CHECK-NOT:    autortfm_disable_sanitizer
// CHECK:        invoke void @MayThrow()
// CHECK:        DtorCallback
// CHECK:        ret void
// CHECK:        landingpad
// CHECK:        DtorCallback
// CHECK:        resume
