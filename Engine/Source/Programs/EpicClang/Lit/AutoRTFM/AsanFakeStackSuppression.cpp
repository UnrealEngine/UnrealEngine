// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=address %linux_x64_options -O2 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,ASAN"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O2 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,NOASAN"

// The AutoRTFM runtime needs address-taken locals on the thread stack, but
// ASan's use-after-return support moves them to a heap "fake stack". ASan
// skips the fake stack for functions containing inline asm, which the
// ICF-defeat asm used to provide. Where that asm is no longer emitted, the
// pass must insert an empty asm instead (no code bytes, so ICF unaffected).
// (#jira SOL-9807).

#include "AutoRTFM.h"

extern "C" void Use(char* P);

// Prefix-tied, so no defeat asm: under ASan it must carry the empty asm and
// must not use the fake stack; without ASan it must contain no asm at all.
// CHECK: define dso_local void @A
// ASAN: call void asm sideeffect "", ""()
// ASAN-NOT: call{{.*}}@__asan_stack_malloc
// NOASAN-NOT: call void asm sideeffect
extern "C" void A(char& X)
{
	char S;
	Use(&S);
	X = 42;
}

// Closed clones never had the defeat asm, so they keep using the fake stack.
// CHECK: define {{.*}}void @__RTFM.A
// ASAN: call{{.*}}@__asan_stack_malloc
extern "C" void UseA(char& X)
{
	AutoRTFM::Transact([&] { A(X); });
}

// No closed mapping, so no defeat asm: same suppression rules apply.
// CHECK: define dso_local void @D
// ASAN: call void asm sideeffect "", ""()
// NOASAN-NOT: call void asm sideeffect
extern "C" AUTORTFM_DISABLE void D(char& X)
{
	char S;
	Use(&S);
	X = 43;
}
