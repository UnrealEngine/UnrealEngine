// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

#include "AutoRTFM.h"

// CHECK: CompileErrorRepeatDifferentMode.cpp:[[# @LINE + 1]]:24: error: {{\[\[}}clang::autortfm]] attribute mode autortfm_mode_enable cannot be used with mode autortfm_mode_disable
class AUTORTFM_DISABLE AUTORTFM_ENABLE Class
{
};
