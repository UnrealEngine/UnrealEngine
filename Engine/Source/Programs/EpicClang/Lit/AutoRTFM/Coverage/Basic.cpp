// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options -check-prefixes=OFF
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options -check-prefixes=ON,ELF
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options -check-prefixes=ON,ELF
// RUN: clang-cl %windows_options -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage /c -Xclang -emit-llvm /O2 /Fo%t_on.ll %s && FileCheck %s %filecheck_options -check-prefixes=ON,COFF --input-file=%t_on.ll

// Coverage is opt-in. With -autortfm-coverage each enabled function gets a flag
// byte in the coverage section, and its closed variant clears that byte on
// entry. A byte still holding 0xFF names a function that never ran in closed
// context.

// Nothing appears unless coverage is asked for.
// OFF-NOT: $covered
// OFF-NOT: autortfm_coverage

// One byte per function, initialised to 0xFF, named after the function it
// describes, and placed in the coverage section for that object format. It is
// hidden, so that it belongs to the image it is linked into and no other.
// ELF: @"__RTFM.$covered.Enabled" = hidden global i8 -1, section "__autortfm_coverage"
// COFF: @"__RTFM.$covered.Enabled" = hidden global i8 -1, section ".artfmc$M"

// The byte outlives the function it describes, since inlining can leave the
// function with no body of its own while callers still record it.
// ON: @llvm.compiler.used = {{.*}}@"__RTFM.$covered.Enabled"

// The open variant is untouched. Only closed execution is measured.
// ON:      define {{.*}} @Enabled(
// ON-NOT:    $coverage_bias
// ON:      }

// The closed variant clears the byte on entry, through a displacement the
// runtime publishes for this image so that it can record coverage in a mapping
// of the coverage file rather than in the image. The store is marked as the
// compiler's own instrumentation, so it is never recorded for rollback, and a
// function that ran stays recorded when its transaction aborts.
// ON:      define {{.*}} @__RTFM.Enabled(
// ON-NEXT:   %[[BIAS:[a-z0-9.]+]] = load i64, ptr @"__RTFM.$coverage_bias"
// ON-NEXT:   %[[AT:[a-z0-9.]+]] = getelementptr i8, ptr @"__RTFM.$covered.Enabled", i64 %[[BIAS]]
// ON-NEXT:   store i8 0, ptr %[[AT]], align 1, !nosanitize

// Recording costs nothing at runtime beyond the store, and calls nothing.
// ON-NOT:    call {{.*}}autortfm_coverage
// ON:      }

extern "C" void Enabled(int* P)
{
	*P = 1;
}
