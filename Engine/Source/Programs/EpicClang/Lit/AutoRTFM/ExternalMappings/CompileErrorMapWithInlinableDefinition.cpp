// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_x64_options -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_aarch64_options -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_x64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_aarch64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s 2>&1 | FileCheck %s %filecheck_options

extern "C" __attribute__((always_inline)) inline void Open() {}
extern "C" void Closed();

// CHECK:      error: external mappings cannot be applied to inlinable functions with a definition
// CHECK-NEXT: external mapping for function 'Open' declared at
extern "C" void CallOpen()
{
    Open();
}
