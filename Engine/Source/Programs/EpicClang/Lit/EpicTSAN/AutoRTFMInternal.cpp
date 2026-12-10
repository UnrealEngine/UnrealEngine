// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Verify that __Instrument_* functions created by EpicTSAN are marked with
// autortfm_mode_internal so that AutoRTFM does not generate closed variants
// or lookup wrappers for them.

// RUN: clang++ -fepictsan -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fepictsan -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fepictsan -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefix=NORTFM
// RUN: clang++ -fepictsan -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefix=NORTFM

extern "C" void InstrumentedStore(int* P)
{
	*P = 42;
}

// Verify that __Instrument_Store has autortfm_mode_internal in its attributes.
// CHECK-DAG: declare void @__Instrument_Store({{.*}}) #[[INSTRUMENT_ATTR:[0-9]+]]

// Verify that __Instrument_FuncEntry has autortfm_mode_internal in its attributes.
// CHECK-DAG: declare void @__Instrument_FuncEntry({{.*}}) #[[INSTRUMENT_ATTR]]

// Verify that __Instrument_FuncExit has autortfm_mode_internal in its attributes.
// CHECK-DAG: declare void @__Instrument_FuncExit({{.*}}) #[[INSTRUMENT_ATTR]]

// Verify the attribute group contains autortfm(4) (internal mode).
// CHECK-DAG: attributes #[[INSTRUMENT_ATTR]] = {{.*}}autortfm(4)

// Verify no closed variants or lookup wrappers are generated for __Instrument_* functions.
// NORTFM-NOT: @__RTFM.{{.*}}__Instrument_
