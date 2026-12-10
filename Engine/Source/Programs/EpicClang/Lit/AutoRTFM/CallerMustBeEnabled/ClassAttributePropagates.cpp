// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_CALLER_MUST_BE_ENABLED applied to a class propagates to every method,
// the same way the AutoRTFM mode attributes do. Calling such a method from an
// open function is an error.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

struct AUTORTFM_CALLER_MUST_BE_ENABLED ApiClass
{
    void Method();
};

AUTORTFM_OPEN void OpenCaller(ApiClass& C)
{
    // CHECK: ClassAttributePropagates.cpp:[[# @LINE + 2]]:{{[0-9]+}}: error: call to function 'Method' must be made from an AutoRTFM-enabled function, but function 'OpenCaller' has mode AUTORTFM_OPEN
    // CHECK: note: function 'Method' requires an AutoRTFM-enabled caller; declared here
    C.Method();
}
