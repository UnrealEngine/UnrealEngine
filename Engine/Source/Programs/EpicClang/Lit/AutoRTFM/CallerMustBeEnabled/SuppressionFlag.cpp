// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The same violation as OpenCaller.cpp, but the
// -autortfm-no-validate-caller-must-be-enabled switch suppresses the validator.
// Verifies the escape hatch lets a build proceed during rollout. Passes iff
// clang returns 0.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -mllvm -autortfm-no-validate-caller-must-be-enabled -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -mllvm -autortfm-no-validate-caller-must-be-enabled -fsyntax-only %s

#include "AutoRTFM/Defines.h"

AUTORTFM_CALLER_MUST_BE_ENABLED void RequiresEnabled();

AUTORTFM_OPEN void OpenCaller()
{
    RequiresEnabled();
}
