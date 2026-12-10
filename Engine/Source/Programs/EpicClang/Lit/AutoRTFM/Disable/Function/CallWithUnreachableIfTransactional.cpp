// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

// UnreachableIfTransactional() uses IsTransactional() -> autortfm_is_context_status()
// rather than IsClosed() -> autortfm_is_closed(). The compiler must still recognize
// this as a valid guard so that code after it can call disabled functions without
// triggering the "Cannot call AutoRTFM-disabled function" error.

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

extern "C" [[clang::autortfm(autortfm_mode_disable), clang::noinline]] void Disabled()
{
	AnExternalFunction();
}

// CHECK-LABEL: @__RTFM.Enabled
extern "C" void Enabled()
{
	AutoRTFM::UnreachableIfTransactional("prevents compile time error");
	Disabled();
}
