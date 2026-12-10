// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -g -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -g -O0 -o - %s | FileCheck %s %filecheck_options 

// CHECK: define dso_local {{(noundef )?}}i32 @_Z10MyFunctionv()
// CHECK:    !dbg ![[#OpenSubprogram:]]
// CHECK: ret i32 42
// CHECK: define dso_local {{(noundef )?}}i32 @__RTFM._Z10MyFunctionv()
// CHECK:    !dbg ![[#ClosedSubprogram:]]
// CHECK: ret i32 42
// CHECK: ![[#OpenSubprogram:]] = distinct !DISubprogram(name: "MyFunction", linkageName: "_Z10MyFunctionv"
// CHECK: ![[#ClosedSubprogram:]] = distinct !DISubprogram(name: "MyFunction", linkageName: "__RTFM._Z10MyFunctionv"
int MyFunction()
{
    return 42;
}
