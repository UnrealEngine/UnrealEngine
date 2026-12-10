// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options

inline int FnA() { return 1; }
inline int FnB() { return 2; }
inline int FnC() { return 3; }

int FnX()
{
    return FnA() + FnB() + FnC();
}

// CHECK: @autortfm_open_to_closed_mappings = private constant [8 x ptr] [ptr @_Z3FnAv, ptr @__RTFM._Z3FnAv, ptr @_Z3FnBv, ptr @__RTFM._Z3FnBv, ptr @_Z3FnCv, ptr @__RTFM._Z3FnCv, ptr null, ptr null] 
// CHECK: @autortfm_open_to_closed_table = private global %autortfm_open_to_closed_table { ptr @autortfm_open_to_closed_mappings, ptr null, ptr null } 
// CHECK: @llvm.global_ctors = appending global [1 x { i32, ptr, ptr }] [{ i32, ptr, ptr } { i32 0, ptr @"__RTFM.$ctor", ptr null }] 

// CHECK-LABEL: define internal void @"__RTFM.$ctor"()
// CHECK:         call preserve_mostcc void @"__RTFM.$abi"() 
// CHECK:         call void @autortfm_register_open_to_closed_functions(ptr @autortfm_open_to_closed_table) 
// CHECK:         ret void 
// CHECK:       } 
