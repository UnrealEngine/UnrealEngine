// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options

// A flag's linkage mirrors its function's, so every copy of a function across
// the link shares one byte and is reported once. Every flag that is not local is
// hidden, so that a link folds the copies within one image and never binds an
// image to another image's byte. Modular.cpp checks that through real links.

// An externally visible function owns its byte outright.
// CHECK-DAG: @"__RTFM.$covered.External" = hidden global i8 -1
extern "C" void External(int* P)
{
	*P = 1;
}

// A weak function's flag is weak too, and is keyed by its own name so that the
// copies fold onto one byte whichever translation unit's function the linker
// keeps. Keying it on the function instead would tie the flag to how the
// function's own comdat is resolved, and an external symbol whose comdat is
// selected twice is defined twice.
// CHECK-DAG: $"__RTFM.$covered._Z6WeakFnPi" = comdat any
// CHECK-DAG: @"__RTFM.$covered._Z6WeakFnPi" = linkonce_odr hidden global i8 -1, section "__autortfm_coverage", comdat
inline void WeakFn(int* P)
{
	*P = 2;
}

// A template instantiation is the case that folding exists for.
// CHECK-DAG: $"__RTFM.$covered._Z9TemplatedIiEvPT_" = comdat any
// CHECK-DAG: @"__RTFM.$covered._Z9TemplatedIiEvPT_" = linkonce_odr hidden global i8 -1, section "__autortfm_coverage", comdat
template<typename T> void Templated(T* P)
{
	*P = 3;
}

// A function local to this translation unit needs no sharing, so its flag stays
// internal and joins no comdat.
// CHECK-DAG: @"__RTFM.$covered._ZL8InternalPi" = internal global i8 -1
static void Internal(int* P)
{
	*P = 4;
}

extern "C" void Use(int* P)
{
	WeakFn(P);
	Templated<int>(P);
	Internal(P);
}
