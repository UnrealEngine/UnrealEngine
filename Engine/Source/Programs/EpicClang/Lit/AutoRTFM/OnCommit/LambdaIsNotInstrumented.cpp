// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

#include "AutoRTFM.h"

// CHECK-NOT: IS_CALLED_IN_CLOSED
extern "C" void IS_CALLED_IN_CLOSED(void*);
static UE_AUTORTFM_FORCENOINLINE void Callee(void* P)
{
	if (autortfm_is_closed()) { IS_CALLED_IN_CLOSED(P); }
}

void CallNoCapture()
{
	AutoRTFM::OnCommit([]
	{
		Callee(nullptr);
	});
}

void CallWithCapture()
{
	int I = 42;
	AutoRTFM::OnCommit([&]
	{
		Callee(&I);
	});
}

void MacroNoCapture()
{
	UE_AUTORTFM_ONCOMMIT()
	{
		Callee(nullptr);
	};
}

void MacroWithCapture()
{
	int I = 42;
	UE_AUTORTFM_ONCOMMIT(&)
	{
		Callee(&I);
	};
}

inline void InlineCallNoCapture()
{
	AutoRTFM::OnCommit([]
	{
		Callee(nullptr);
	});
}

inline void InlineCallWithCapture()
{
	int I = 42;
	AutoRTFM::OnCommit([&]
	{
		Callee(&I);
	});
}

inline void InlineMacroNoCapture()
{
	UE_AUTORTFM_ONCOMMIT()
	{
		Callee(nullptr);
	};
}

inline void InlineMacroWithCapture()
{
	int I = 42;
	UE_AUTORTFM_ONCOMMIT(&)
	{
		Callee(&I);
	};
}
