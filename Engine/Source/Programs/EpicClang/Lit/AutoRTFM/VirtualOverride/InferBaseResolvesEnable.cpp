// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_INFER base with a body that has no disabled-call edges
// resolves to AUTORTFM_ENABLE in the fixpoint. An AUTORTFM_ENABLE override
// matches the resolved mode and should not error. Validates that the
// override walker uses post-fixpoint resolved modes.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    AUTORTFM_INFER virtual void Foo() {}
};

struct Derived : Base
{
    void Foo() override {}
};
