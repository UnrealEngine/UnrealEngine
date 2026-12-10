// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll
// RUN: clang-cl %windows_options -fautortfm -fsanitize=autortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2San.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2San.ll

// Calling a virtual function through a pointer-to-member goes via an MS ABI
// vcall thunk (??_9...). When such a thunk is reachable from closed code, we
// expect it to be treated like any other enable-mode function: it has a
// __RTFM. closed variant, and its magic prefix maps the open thunk to that
// variant so the runtime can resolve the call. This must hold at every
// optimization level and with the sanitizer enabled.

#include "AutoRTFM.h"

struct Base
{
	virtual ~Base() = default;
	virtual int Virtual(int X) = 0;

	// noinline keeps the member-pointer call out of Entry, where the optimizer
	// would otherwise see the concrete object and devirtualize it away.
	__declspec(noinline) int CallThroughMemberPointer(int X)
	{
		auto Member = &Base::Virtual;
		return (this->*Member)(X);
	}
};

struct Derived final : Base
{
	int Virtual(int X) override { return X + 1; }
};

extern "C" int Entry(int X)
{
	Derived Object;
	return Object.CallThroughMemberPointer(X);
}

// CHECK: define {{.*}} void @"[[THUNK:[?][?]_9Base@@[^"]*]]"{{.*}}prefix i64 add (i64 {{.*}}ptrtoint (ptr @"__RTFM.[[THUNK]]" to i64)
// CHECK: define {{.*}} void @"__RTFM.[[THUNK]]"(
