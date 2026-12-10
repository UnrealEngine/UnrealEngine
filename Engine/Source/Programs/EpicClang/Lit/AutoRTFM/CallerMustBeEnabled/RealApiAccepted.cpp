// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The real-API accepted cases: AutoRTFM::OnAbort with EOpenBehavior::SameAsClosed
// is legitimately callable from open code (it registers with the active
// transaction), so its condition is false and no diagnostic fires. Calling the
// default OnAbort from an enabled function is also fine. Passes iff clang
// returns 0.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM.h"

// SameAsClosed overload from open code: accepted.
AUTORTFM_OPEN void OpenFnSameAsClosed()
{
    AutoRTFM::OnAbort<AutoRTFM::EOpenBehavior::SameAsClosed>([]{});
}

// Default overload from an enabled function: accepted.
void EnabledFn()
{
    AutoRTFM::OnAbort([]{});
    AutoRTFM::OnCommit([]{});
    AutoRTFM::Open([]{});
}
