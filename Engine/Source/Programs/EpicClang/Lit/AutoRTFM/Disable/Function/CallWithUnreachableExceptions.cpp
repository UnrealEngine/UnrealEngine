// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options -fautortfm /EHsc /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll
// RUN: clang-cl %windows_options -fautortfm /EHsc /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll

// Same as CallWithUnreachable, but with C++ exceptions enabled and a noexcept
// caller. When a noexcept function calls a potentially-throwing function like
// UnreachableIfClosed (which is not noexcept), the call is lowered as an
// `invoke` instruction to handle the implicit std::terminate on exception.
// The guard detection must recognise `invoke` instructions as guard calls,
// not just `call` instructions.

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

extern "C" [[clang::autortfm(autortfm_mode_disable), clang::noinline]] void Disabled()
{
	AnExternalFunction();
}

// CHECK-LABEL: @__RTFM.Enabled
extern "C" void Enabled() noexcept
{
	AutoRTFM::UnreachableIfClosed("prevents compile time error");
	Disabled();
}
