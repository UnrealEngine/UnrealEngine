// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O0 -fPIC -S -emit-llvm -o %t.x64.ll %s
// RUN: opt -passes=verify -disable-output %t.x64.ll
// RUN: FileCheck %s %filecheck_options --input-file=%t.x64.ll --check-prefixes=IR,ELF
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O0 -fPIC -S -emit-llvm -o %t.arm64.ll %s
// RUN: opt -passes=verify -disable-output %t.arm64.ll
// RUN: FileCheck %s %filecheck_options --input-file=%t.arm64.ll --check-prefixes=IR,ELF
// RUN: clang-cl %windows_options -fautortfm /clang:-O0 /c -Xclang -emit-llvm /Fo%t.win.ll %s
// RUN: opt -passes=verify -disable-output %t.win.ll
// RUN: FileCheck %s %filecheck_options --input-file=%t.win.ll --check-prefix=IR
// RUN: clang++ -target x86_64-apple-macosx -fautortfm -fno-exceptions -mllvm -autortfm-verify -O0 -S -emit-llvm -o %t.mac.ll %s
// RUN: opt -passes=verify -disable-output %t.mac.ll
// RUN: FileCheck %s %filecheck_options --input-file=%t.mac.ll --check-prefix=MACH
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O0 -fPIC -c -o %t.one.o %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O0 -fPIC -DOTHER -c -o %t.two.o %s
// RUN: clang++ %linux_x64_options -fuse-ld=lld -nostdlib -shared -rdynamic -o %t.so %t.one.o %t.two.o
// RUN: llvm-readelf --dyn-syms %t.so | FileCheck %s %filecheck_options --check-prefixes=DYNSYM,RUNTIME --implicit-check-not=__RTFM.$lookup --implicit-check-not=__RTFM.$cached_var
// RUN: llvm-nm --defined-only %t.so | FileCheck %s %filecheck_options --check-prefix=LOCAL --implicit-check-not=__RTFM.$lookup --implicit-check-not=__RTFM.$cached_var
// RUN: clang++ %linux_x64_options -fuse-ld=lld -nostdlib -rdynamic -Wl,-e,Caller -Wl,--unresolved-symbols=ignore-all -o %t.exe %t.one.o %t.two.o
// RUN: llvm-readelf --dyn-syms %t.exe | FileCheck %s %filecheck_options --check-prefix=DYNSYM --implicit-check-not=__RTFM.$lookup --implicit-check-not=__RTFM.$cached_var

// Named-call helpers and caches are hidden and local to each linked image.
// Static-link copies coalesce, while closed clones and runtime API symbols
// retain their dynamic visibility.

extern "C" int Callee(int);
extern "C" int Variadic(int, ...);
#ifndef OTHER
extern "C" int Caller(int Value)
#else
extern "C" int OtherCaller(int Value)
#endif
{
    return Callee(Value) + Variadic(Value, 1);
}

// IR-DAG: $"__RTFM.$cached_var.Callee" = comdat any
// IR-DAG: $"__RTFM.$cached_var.Variadic" = comdat any
// IR-DAG: $"__RTFM.$lookup.Callee" = comdat any
// IR-DAG: $"__RTFM.$lookup.Variadic" = comdat any
// IR-DAG: @"__RTFM.$cached_var.Callee" = linkonce_odr hidden global ptr @__RTFM.Callee, comdat
// IR-DAG: @"__RTFM.$cached_var.Variadic" = linkonce_odr hidden global ptr @__RTFM.Variadic, comdat
// IR-DAG: define linkonce_odr hidden {{.*}}ptr @"__RTFM.$lookup.Callee"() unnamed_addr comdat
// IR-DAG: define linkonce_odr hidden {{.*}}ptr @"__RTFM.$lookup.Variadic"() unnamed_addr comdat
// MACH-DAG: @"__RTFM.$cached_var.Callee" = linkonce_odr hidden global ptr @__RTFM.Callee
// MACH-DAG: @"__RTFM.$cached_var.Variadic" = linkonce_odr hidden global ptr @__RTFM.Variadic
// MACH-DAG: define linkonce_odr hidden {{.*}}ptr @"__RTFM.$lookup.Callee"() unnamed_addr
// MACH-DAG: define linkonce_odr hidden {{.*}}ptr @"__RTFM.$lookup.Variadic"() unnamed_addr
// ELF-DAG: declare extern_weak {{.*}}@__RTFM.Callee(i32{{.*}}) unnamed_addr
// ELF-DAG: declare extern_weak {{.*}}@__RTFM.Variadic(i32{{.*}}...) unnamed_addr
// DYNSYM-DAG: {{.*}} Caller
// DYNSYM-DAG: {{.*}} __RTFM.Caller
// DYNSYM-DAG: {{.*}} OtherCaller
// DYNSYM-DAG: {{.*}} __RTFM.OtherCaller
// RUNTIME-DAG: {{.*}} autortfm_lookup_function
// LOCAL: {{[0-9a-f]+}} {{[bd]}} __RTFM.$cached_var.Callee{{$}}
// LOCAL: {{[0-9a-f]+}} {{[bd]}} __RTFM.$cached_var.Variadic{{$}}
// LOCAL: {{[0-9a-f]+}} t __RTFM.$lookup.Callee{{$}}
// LOCAL: {{[0-9a-f]+}} t __RTFM.$lookup.Variadic{{$}}
