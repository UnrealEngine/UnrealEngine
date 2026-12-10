// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -fsanitize-coverage=inline-8bit-counters %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck --check-prefix=COUNTERS %s %filecheck_options --implicit-check-not=autortfm_record_write_1
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize-coverage=inline-bool-flag %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck --check-prefix=FLAGS %s %filecheck_options --implicit-check-not=autortfm_record_write_1
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize-coverage=stack-depth %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck --check-prefix=STACK %s %filecheck_options --implicit-check-not=autortfm_record_write_8

// A closed variant updates SanitizerCoverage state in place: the inline 8-bit
// counters, the inline bool flags and the lowest-stack record are written
// without being recorded for rollback, while the function's other global writes
// are still recorded.

#include "AutoRTFM.h"

extern "C" void SomeFunctionDeclaration();

int Global;

// COUNTERS-LABEL: define {{.*}}@__RTFM.WriteGlobal(
// COUNTERS: store i8 {{.*}}@__sancov_gen_
// COUNTERS: @autortfm_record_write_4(ptr {{.*}}Global
// COUNTERS: ret void

// FLAGS-LABEL: define {{.*}}@__RTFM.WriteGlobal(
// FLAGS: store i1 true, ptr {{.*}}@__sancov_gen_
// FLAGS: @autortfm_record_write_4(ptr {{.*}}Global
// FLAGS: ret void

// STACK-LABEL: define {{.*}}@__RTFM.WriteGlobal(
// STACK: store i64 {{.*}}@__sancov_lowest_stack
// STACK: @autortfm_record_write_4(ptr {{.*}}Global
// STACK: ret void
extern "C" void WriteGlobal()
{
	Global = 42;
	SomeFunctionDeclaration();
}

// COUNTERS-LABEL: define {{.*}}@__RTFM.WriteGlobalIf(
// COUNTERS: store i8 {{.*}}, ptr getelementptr {{.*}}@__sancov_gen_
// COUNTERS: @autortfm_record_write_4(ptr {{.*}}Global
// COUNTERS: ret void

// FLAGS-LABEL: define {{.*}}@__RTFM.WriteGlobalIf(
// FLAGS: store i1 true, ptr getelementptr {{.*}}@__sancov_gen_
// FLAGS: @autortfm_record_write_4(ptr {{.*}}Global
// FLAGS: ret void
extern "C" void WriteGlobalIf(bool C)
{
	if (C)
	{
		Global = 13;
		SomeFunctionDeclaration();
	}
}
