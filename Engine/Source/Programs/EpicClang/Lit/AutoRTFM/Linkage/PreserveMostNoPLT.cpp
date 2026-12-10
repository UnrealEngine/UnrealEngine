// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O2 -fPIC -S -o %t.x64.O2.s %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.x64.O2.s --check-prefix=X64
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O0 -fPIC -S -o %t.x64.O0.s %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.x64.O0.s --check-prefix=X64
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O2 -fPIC -S -o %t.arm64.O2.s %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.arm64.O2.s --check-prefix=ARM64
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O0 -fPIC -S -o %t.arm64.O0.s %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.arm64.O0.s --check-prefix=ARM64

// AutoRTFM calls autortfm_lookup_function with the preserve_most convention.
// On ELF, the call uses a GOT slot so the lazy resolver cannot clobber
// registers that the convention requires the callee to preserve.

extern "C" int Callee(int);

extern "C" int Caller(int Value)
{
    return Callee(Value);
}

// X64-NOT: autortfm_lookup_function@PLT
// X64:     {{callq \*|movq }}autortfm_lookup_function@GOTPCREL(%rip)
// X64-NOT: autortfm_lookup_function@PLT

// ARM64-NOT: bl autortfm_lookup_function
// ARM64:     adrp {{x[0-9]+}}, :got:autortfm_lookup_function
// ARM64:     ldr {{x[0-9]+}}, [{{x[0-9]+}}, :got_lo12:autortfm_lookup_function]
// ARM64:     blr {{x[0-9]+}}
// ARM64-NOT: bl autortfm_lookup_function
