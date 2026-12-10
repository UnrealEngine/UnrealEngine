// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

// CHECK: error: function 'Inferred' annotated with autortfm(infer) must have a visible body
AUTORTFM_INFER void Inferred();

void Callee()
{
    Inferred();
}
