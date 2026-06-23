// Copyright Epic Games, Inc. All Rights Reserved.

// Same mismatch as EnableBaseDisableOverride.cpp, but passes the
// -autortfm-no-validate-override-modes switch to suppress the validator.
// Verifies the escape hatch lets a build proceed during rollout.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -mllvm -autortfm-no-validate-override-modes -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -mllvm -autortfm-no-validate-override-modes -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    virtual void Foo() {}
};

struct Derived : Base
{
    AUTORTFM_DISABLE void Foo() override {}
};
