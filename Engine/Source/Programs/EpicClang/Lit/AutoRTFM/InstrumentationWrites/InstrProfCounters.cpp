// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -fprofile-instr-generate -fcoverage-mapping %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_record_write_8
// RUN: clang++ -fautortfm -fno-exceptions -fprofile-instr-generate -fcoverage-mapping %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_record_write_8
// RUN: clang++ -fautortfm -fno-exceptions -fprofile-instr-generate %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_record_write_8
// RUN: clang-cl %windows_options -fautortfm /clang:-fprofile-instr-generate /clang:-fcoverage-mapping /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll --implicit-check-not=autortfm_record_write_8
// RUN: clang-cl %windows_options -fautortfm /clang:-fprofile-instr-generate /clang:-fcoverage-mapping /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll --implicit-check-not=autortfm_record_write_8
// RUN: clang++ -fautortfm -fno-exceptions -fprofile-instr-generate -fcoverage-mapping -fprofile-update=atomic %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck --check-prefix=ATOMIC %s %filecheck_options --implicit-check-not=autortfm_atomic_hazard
// RUN: clang++ -fautortfm -fno-exceptions -fprofile-instr-generate -fcoverage-mapping -mllvm -runtime-counter-relocation %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck --check-prefix=RELOC %s %filecheck_options --implicit-check-not=autortfm_record_write_8
// RUN: clang++ -fautortfm -fno-exceptions -fprofile-instr-generate -fcoverage-mapping -mllvm -runtime-counter-relocation %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck --check-prefix=RELOC %s %filecheck_options --implicit-check-not=autortfm_record_write_8
// RUN: clang++ -fautortfm -fno-exceptions -fprofile-instr-generate -fcoverage-mapping -fprofile-update=atomic -mllvm -runtime-counter-relocation %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck --check-prefix=RELOCATOMIC %s %filecheck_options --implicit-check-not=autortfm_atomic_hazard
// RUN: clang++ -fautortfm -fno-exceptions -fprofile-instr-generate -fcoverage-mapping %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O2 -o - %s | FileCheck --check-prefix=SANITIZER %s %filecheck_options --implicit-check-not='{{autortfm_sanitizer_open_write\(ptr .*__profc_}}'
// RUN: clang++ -fautortfm -fno-exceptions -fprofile-instr-generate -fcoverage-mapping -fcoverage-mcdc %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck --check-prefix=MCDC %s %filecheck_options --implicit-check-not=autortfm_record_write_1

// A closed variant updates the counters of -fprofile-instr-generate in place,
// whether a counter is addressed directly, through an offset into the counter
// array, or through the bias-relocated address of -runtime-counter-relocation,
// and likewise the MC/DC bitmaps of -fcoverage-mcdc. No counter or bitmap store
// is recorded for rollback and no atomic counter update is an atomic hazard,
// while the function's other global writes are still recorded. The open
// sanitizer does not monitor counter writes either.

#include "AutoRTFM.h"

extern "C" void SomeFunctionDeclaration();

int Global;

// CHECK-LABEL: define {{.*}}@__RTFM.WriteGlobal(
// CHECK: store i64 {{.*}}, ptr @__profc_WriteGlobal,
// CHECK: @autortfm_record_write_4(ptr {{.*}}Global
// CHECK: ret void

// ATOMIC-LABEL: define {{.*}}@__RTFM.WriteGlobal(
// ATOMIC: atomicrmw add ptr @__profc_WriteGlobal, i64 1 monotonic
// ATOMIC: @autortfm_record_write_4(ptr {{.*}}Global
// ATOMIC: ret void

// RELOC-LABEL: define {{.*}}@__RTFM.WriteGlobal(
// RELOC: load i64, ptr @__llvm_profile_counter_bias
// RELOC: store i64 {{.*}}, ptr %
// RELOC: @autortfm_record_write_4(ptr {{.*}}Global
// RELOC: ret void

// RELOCATOMIC-LABEL: define {{.*}}@__RTFM.WriteGlobal(
// RELOCATOMIC: load i64, ptr @__llvm_profile_counter_bias
// RELOCATOMIC: atomicrmw add ptr %{{.*}}, i64 1 monotonic
// RELOCATOMIC: @autortfm_record_write_4(ptr {{.*}}Global
// RELOCATOMIC: ret void
extern "C" void WriteGlobal()
{
	Global = 42;
}

// CHECK-LABEL: define {{.*}}@__RTFM.WriteGlobalIf(
// CHECK: store i64 {{.*}}, ptr @__profc_WriteGlobalIf,
// CHECK: store i64 {{.*}}, ptr getelementptr inbounds {{.*}}@__profc_WriteGlobalIf
// CHECK: @autortfm_record_write_4(ptr {{.*}}Global
// CHECK: ret void

// ATOMIC-LABEL: define {{.*}}@__RTFM.WriteGlobalIf(
// ATOMIC: atomicrmw add ptr @__profc_WriteGlobalIf, i64 1 monotonic
// ATOMIC: atomicrmw add ptr getelementptr inbounds {{.*}}@__profc_WriteGlobalIf{{.*}}, i64 1 monotonic
// ATOMIC: @autortfm_record_write_4(ptr {{.*}}Global
// ATOMIC: ret void

// RELOC-LABEL: define {{.*}}@__RTFM.WriteGlobalIf(
// RELOC: load i64, ptr @__llvm_profile_counter_bias
// RELOC: store i64 {{.*}}, ptr %
// RELOC: store i64 {{.*}}, ptr %
// RELOC: @autortfm_record_write_4(ptr {{.*}}Global
// RELOC: ret void

// RELOCATOMIC-LABEL: define {{.*}}@__RTFM.WriteGlobalIf(
// RELOCATOMIC: load i64, ptr @__llvm_profile_counter_bias
// RELOCATOMIC: atomicrmw add ptr %{{.*}}, i64 1 monotonic
// RELOCATOMIC: atomicrmw add ptr %{{.*}}, i64 1 monotonic
// RELOCATOMIC: @autortfm_record_write_4(ptr {{.*}}Global
// RELOCATOMIC: ret void
extern "C" void WriteGlobalIf(bool C)
{
	if (C)
	{
		Global = 13;
		SomeFunctionDeclaration();
	}
}

// MCDC-LABEL: define {{.*}}@__RTFM.Decide(
// MCDC: store i8 {{.*}}, ptr @__profbm_Decide
// MCDC: @autortfm_record_write_4(ptr {{.*}}Global
// MCDC: ret void
extern "C" void Decide(bool A, bool B)
{
	if (A && B)
	{
		Global = 1;
	}
}

// SANITIZER-LABEL: define {{.*}}@WriteGlobal(
// SANITIZER: store i64 {{.*}}, ptr @__profc_WriteGlobal,
// SANITIZER: @autortfm_sanitizer_open_write(ptr {{.*}}Global
// SANITIZER: ret void

// SANITIZER-LABEL: define {{.*}}@WriteGlobalIf(
// SANITIZER: store i64 {{.*}}, ptr @__profc_WriteGlobalIf,
// SANITIZER: store i64 {{.*}}, ptr getelementptr inbounds {{.*}}@__profc_WriteGlobalIf
// SANITIZER: @autortfm_sanitizer_open_write(ptr {{.*}}Global
// SANITIZER: ret void
