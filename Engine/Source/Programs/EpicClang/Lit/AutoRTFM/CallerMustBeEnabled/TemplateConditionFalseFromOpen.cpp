// Copyright Epic Games, Inc. All Rights Reserved.

// The Api<EBehavior::B> instantiation has a false condition, so the
// caller-must-be-enabled requirement does not apply and calling it from an open
// function is accepted. Passes iff clang returns 0.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

enum class EBehavior { A, B };

template <EBehavior Behavior>
AUTORTFM_CALLER_MUST_BE_ENABLED_IF(Behavior == EBehavior::A) void Api() {}

AUTORTFM_OPEN void OpenCaller()
{
    Api<EBehavior::B>();
}
