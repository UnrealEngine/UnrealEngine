// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options -fautortfm /hotpatch /c -Xclang -emit-llvm /O2 /Fo%t_hotpatch.ll %s
// RUN: FileCheck %s %filecheck_options -check-prefixes=HOTPATCH --input-file=%t_hotpatch.ll
// RUN: FileCheck %s %filecheck_options -check-prefixes=CLOSED --input-file=%t_hotpatch.ll
// RUN: FileCheck %s %filecheck_options -check-prefixes=TRAMP --input-file=%t_hotpatch.ll
// RUN: FileCheck %s %filecheck_options -check-prefixes=TRAMPDECL --input-file=%t_hotpatch.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_plain.ll %s && FileCheck %s %filecheck_options -check-prefixes=PLAIN --input-file=%t_plain.ll
// RUN: clang-cl %windows_options -fautortfm /hotpatch /c /O2 /FA /Fa%t_hotpatch.s /Fo%t_hotpatch.obj %s
// RUN: FileCheck %s %filecheck_options -check-prefixes=ASM --input-file=%t_hotpatch.s
// RUN: FileCheck %s %filecheck_options -check-prefixes=ASMTRAMP --input-file=%t_hotpatch.s
// RUN: FileCheck %s %filecheck_options -check-prefixes=ASMTRAMPDECL --input-file=%t_hotpatch.s

// On Windows, a hot-patchable function's magic prefix word is followed by eight
// int3 padding bytes, so the word sits 16 bytes before the entry point and the
// bytes immediately before the entry are padding. Without /hotpatch the prefix
// is the magic word alone.

#include "AutoRTFM.h"

// HOTPATCH: define {{.*}} @Foo(
// HOTPATCH-SAME: prefix <{ i64, [8 x i8] }> <{ i64 add (i64 {{.*}}ptrtoint (ptr @__RTFM.Foo to i64){{.*}}, [8 x i8] c"\CC\CC\CC\CC\CC\CC\CC\CC" }>

// Closed functions are only reached through the magic prefix, so they have none.
// CLOSED-NOT: define {{.*}} @__RTFM.Foo({{.*}} prefix

// PLAIN: define {{.*}} @Foo(
// PLAIN-SAME: prefix i64 add (i64 {{.*}}ptrtoint (ptr @__RTFM.Foo to i64)
// PLAIN-NOT: [8 x i8]

// ASM: .quad __RTFM.Foo{{[-+][0-9]+}}
// ASM-NEXT: .zero 8,204
// ASM-NEXT: Foo:

extern "C" void Foo(int* P)
{
	*P = 42;
}

// Taking the address of an open function routes it through a mode trampoline,
// which becomes the entry point reached through the pointer or vtable slot. It
// must stay hot-patchable, so it inherits /hotpatch and the padded prefix.

// TRAMP: define {{.*}} @__RTFM.ModeTrampoline.HotPatchableOpen({{.*}}) #[[ATTR:[0-9]+]] {{.*}}prefix <{ i64, [8 x i8] }>
// TRAMP: attributes #[[ATTR]] = {{.*}}"patchable-function"="prologue-short-redirect"

// ASMTRAMP: .quad __RTFM.__RTFM.ModeTrampoline.HotPatchableOpen{{[-+][0-9]+}}
// ASMTRAMP-NEXT: .zero 8,204
// ASMTRAMP-NEXT: __RTFM.ModeTrampoline.HotPatchableOpen:

using Fn = void (*)(int*);

extern "C" AUTORTFM_OPEN void HotPatchableOpen(int* P)
{
	*P = 42;
}

// A global function pointer keeps the trampoline's address live.
Fn GHotPatchablePtr = &HotPatchableOpen;

// Clang marks only definitions as hot-patchable, so a trampoline for a function
// that is merely declared here, such as an imported virtual, learns about
// /hotpatch from the module.

// TRAMPDECL: define {{.*}} @__RTFM.ModeTrampoline.DeclaredOpen({{.*}}) #[[ATTR:[0-9]+]] {{.*}}prefix <{ i64, [8 x i8] }>
// TRAMPDECL: attributes #[[ATTR]] = {{.*}}"patchable-function"="prologue-short-redirect"

// ASMTRAMPDECL: .quad __RTFM.__RTFM.ModeTrampoline.DeclaredOpen{{[-+][0-9]+}}
// ASMTRAMPDECL-NEXT: .zero 8,204
// ASMTRAMPDECL-NEXT: __RTFM.ModeTrampoline.DeclaredOpen:

extern "C" AUTORTFM_OPEN void DeclaredOpen(int* P);

Fn GDeclaredPtr = &DeclaredOpen;
