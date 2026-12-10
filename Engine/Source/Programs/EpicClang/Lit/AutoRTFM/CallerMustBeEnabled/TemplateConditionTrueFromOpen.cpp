// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The condition of AUTORTFM_CALLER_MUST_BE_ENABLED_IF may depend on a template
// parameter and is re-evaluated per instantiation. For the Api<EBehavior::A>
// instantiation the condition is true, so calling it from an open function is an
// error. This mirrors how AutoRTFM::OnCommit<EOpenBehavior::Default> requires an
// enabled caller while the SameAsClosed instantiation does not.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

enum class EBehavior { A, B };

template <EBehavior Behavior>
AUTORTFM_CALLER_MUST_BE_ENABLED_IF(Behavior == EBehavior::A) void Api() {}

AUTORTFM_OPEN void OpenCaller()
{
    // CHECK: TemplateConditionTrueFromOpen.cpp:[[# @LINE + 1]]:{{[0-9]+}}: error: call to {{.*}} must be made from an AutoRTFM-enabled function, but function 'OpenCaller' has mode AUTORTFM_OPEN
    Api<EBehavior::A>();
}
