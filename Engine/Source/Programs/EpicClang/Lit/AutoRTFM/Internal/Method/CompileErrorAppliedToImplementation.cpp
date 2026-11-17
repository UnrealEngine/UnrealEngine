// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

class Class
{
    void Method();
};

// CHECK: CompileErrorAppliedToImplementation.cpp:[[# @LINE + 1]]:3: error: '{{(clang::)?}}autortfm' attribute does not appear on the first declaration
[[clang::autortfm(autortfm_mode_internal)]] void Class::Method() {}
