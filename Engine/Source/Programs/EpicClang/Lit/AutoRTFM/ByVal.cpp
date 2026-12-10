// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o %t_linx64.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_linx64.ll

#include "AutoRTFM.h"

struct ALargeStruct{ int i[32]; };

extern "C" void ExternFn(ALargeStruct);
extern "C" void VisibleFn(ALargeStruct) {}

// CHECK-LABEL: define dso_local void @CallExternFn()
// CHECK:       call void @ExternFn(ptr noundef byval(%struct.ALargeStruct) 

// CHECK-LABEL: define dso_local void @__RTFM.CallExternFn()
// CHECK:       %[[FN:[0-9a-zA-Z_.]+]] = call preserve_mostcc ptr @"__RTFM.$lookup.ExternFn"() 
// CHECK:       call void %[[FN]](ptr noundef byval(%struct.ALargeStruct) align 8 %{{[0-9a-zA-Z_.]+}})

extern "C" void CallExternFn()
{
	ExternFn(ALargeStruct{});
}

// CHECK-LABEL: define dso_local void @CallVisibleFn()
// CHECK:       call void @VisibleFn(ptr noundef byval(%struct.ALargeStruct)

// CHECK-LABEL: define dso_local void @__RTFM.CallVisibleFn()
// CHECK:       call void @__RTFM.VisibleFn(ptr noundef byval(%struct.ALargeStruct)

extern "C" void CallVisibleFn()
{
	VisibleFn(ALargeStruct{});
}
