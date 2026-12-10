// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_CALLER_MUST_BE_ENABLED_IF with a condition that evaluates to true
// behaves like the unconditional attribute.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

AUTORTFM_CALLER_MUST_BE_ENABLED_IF(1 == 1) void RequiresIfTrue();

AUTORTFM_OPEN void OpenCaller()
{
    // CHECK: ConditionTrueFromOpen.cpp:[[# @LINE + 2]]:{{[0-9]+}}: error: call to function 'RequiresIfTrue' must be made from an AutoRTFM-enabled function, but function 'OpenCaller' has mode AUTORTFM_OPEN
    // CHECK: note: function 'RequiresIfTrue' requires an AutoRTFM-enabled caller; declared here
    RequiresIfTrue();
}
