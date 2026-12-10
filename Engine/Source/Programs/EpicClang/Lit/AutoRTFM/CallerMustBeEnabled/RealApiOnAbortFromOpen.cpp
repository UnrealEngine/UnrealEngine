// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// End-to-end check on the real API: AutoRTFM::OnAbort (default EOpenBehavior)
// carries AUTORTFM_CALLER_MUST_BE_ENABLED_IF, so calling it from an
// AUTORTFM_OPEN function is an error. From open code the work would be silently
// ignored, which is exactly the footgun the attribute catches.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

AUTORTFM_OPEN void OpenFn()
{
    // CHECK: RealApiOnAbortFromOpen.cpp:[[# @LINE + 1]]:{{[0-9]+}}: error: call to {{.*}} must be made from an AutoRTFM-enabled function, but function 'OpenFn' has mode AUTORTFM_OPEN
    AutoRTFM::OnAbort([]{});
}
