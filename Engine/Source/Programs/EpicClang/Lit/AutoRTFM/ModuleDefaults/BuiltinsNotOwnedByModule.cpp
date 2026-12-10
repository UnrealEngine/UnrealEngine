// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo disable ModuleUnderTest %/S > %t.adm
// RUN: echo enable AutoRTFM %autortfm_public_dir >> %t.adm
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s
// RUN: FileCheck %s %filecheck_options < %t_winOd.ll

// A compiler builtin belongs to no module, so it keeps the plain enable default
// however the translation unit reaches it.
//
// The builtins are spelled directly rather than reached through <stdarg.h>,
// because the va_start macro resolves to a different builtin on each of the
// targets under test, and the contract here is about builtins rather than about
// any one header.

#include "AutoRTFM.h"

using FVaList = __builtin_va_list;

AUTORTFM_ENABLE int SumFromEnabledInDisabledModule(int Count, ...)
{
	FVaList Args;
	__builtin_va_start(Args, Count);
	int Total = 0;
	for (int Index = 0; Index < Count; ++Index)
	{
		Total += __builtin_va_arg(Args, int);
	}
	__builtin_va_end(Args);
	return Total;
}

int SumDefaultedToDisable(int Count, ...)
{
	FVaList Args;
	__builtin_va_start(Args, Count);
	int Total = 0;
	for (int Index = 0; Index < Count; ++Index)
	{
		Total += __builtin_va_arg(Args, int);
	}
	__builtin_va_end(Args);
	return Total;
}

AUTORTFM_ENABLE int SumFromEnabledAfterDisabledUse(int Count, ...)
{
	FVaList Args;
	__builtin_va_start(Args, Count);
	int Total = 0;
	for (int Index = 0; Index < Count; ++Index)
	{
		Total += __builtin_va_arg(Args, int);
	}
	__builtin_va_end(Args);
	return Total;
}

static_assert(AUTORTFM_MODE_OF(&SumFromEnabledInDisabledModule) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&SumDefaultedToDisable) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&SumFromEnabledAfterDisabledUse) == autortfm_mode_enable);

// CHECK-DAG: __RTFM.{{.*}}SumFromEnabledInDisabledModule
// CHECK-DAG: __RTFM.{{.*}}SumFromEnabledAfterDisabledUse
// CHECK-NOT: __RTFM.{{.*}}SumDefaultedToDisable
