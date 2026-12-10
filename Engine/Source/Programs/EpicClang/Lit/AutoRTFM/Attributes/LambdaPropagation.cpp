// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests attribute propagation rules for inner lambdas.
//
// [[clang::autortfm(mode)]] (AUTORTFM_DISABLE, AUTORTFM_ENABLE, AUTORTFM_OPEN)
// SHOULD propagate.
//
// Uses O0 so lambdas are separate functions with visible mode attributes.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

// --- AUTORTFM_DISABLE propagates: lambda is disabled (no __RTFM variant) ---
// CHECK-NOT: __RTFM.{{.*}}DisabledOuter{{.*}}$_0
AUTORTFM_DISABLE void DisabledOuter()
{
	[]{ AnExternalFunction(); }();
}

// --- AUTORTFM_OPEN propagates: lambda is open (has trampoline __RTFM variant) ---
// CHECK: define internal{{.*}}__RTFM.{{.*}}OpenAttrOuter{{.*}}$_0
AUTORTFM_OPEN void OpenAttrOuter()
{
	[]{ AnExternalFunction(); }();
}

// --- AUTORTFM_ENABLE propagates: lambda has closed variant ---
// CHECK: define internal{{.*}}__RTFM.{{.*}}EnabledOuter{{.*}}$_0
AUTORTFM_ENABLE void EnabledOuter()
{
	[]{ AnExternalFunction(); }();
}
