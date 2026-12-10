// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

class Class
{
    // CHECK: CompileErrorRepeatWithConditional.cpp:[[# @LINE + 1]]:22: error: {{\[\[}}clang::autortfm]] attribute mode autortfm_mode_disable cannot be repeated with conditions
    AUTORTFM_DISABLE AUTORTFM_DISABLE_IF(true) void Method() {}
};
