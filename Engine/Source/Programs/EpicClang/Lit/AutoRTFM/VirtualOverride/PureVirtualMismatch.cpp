// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A pure-virtual base method still carries a declared mode. An enable
// override of a disable pure-virtual base is safe (closed code can't
// statically reach the disable base virtual); this test confirms that
// pure-virtuals participate in the validator the same way concrete
// virtuals do, without producing a false positive here.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    AUTORTFM_DISABLE virtual void Foo() = 0;
};

struct Derived : Base
{
    void Foo() override {}
};
