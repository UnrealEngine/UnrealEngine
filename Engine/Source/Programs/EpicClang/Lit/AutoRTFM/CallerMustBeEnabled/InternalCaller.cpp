// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A function marked AUTORTFM_CALLER_MUST_BE_ENABLED cannot be called from an
// internal-mode function.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

AUTORTFM_CALLER_MUST_BE_ENABLED void RequiresEnabled();

[[clang::autortfm(autortfm_mode_internal)]] void InternalCaller()
{
    // CHECK: InternalCaller.cpp:[[# @LINE + 2]]:{{[0-9]+}}: error: call to function 'RequiresEnabled' must be made from an AutoRTFM-enabled function, but function 'InternalCaller' has mode AUTORTFM_INTERNAL
    // CHECK: note: function 'RequiresEnabled' requires an AutoRTFM-enabled caller; declared here
    RequiresEnabled();
}
