// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s

// Verifies that __autortfm_get_mode applied to a virtual function returns
// the declared mode of the static dispatch target (the base method named
// in the expression). This matches the prior pipeline's behaviour: the
// frontend has no visibility into the dynamic type at the call site, so
// the mode reported is the mode of the named method.
//
// This is intentionally NOT mode-of-the-dynamic-callee. Making virtual
// calls mode-aware will be implemented later. This test pins down the
// current contract so future changes are deliberate.

#include "AutoRTFM.h"

struct Base
{
    virtual void Enabled() {}
    AUTORTFM_DISABLE virtual void Disabled() {}
    AUTORTFM_OPEN virtual void Open() {}
};

struct Derived : Base
{
    void Enabled() override {}
    AUTORTFM_DISABLE void Disabled() override {}
    AUTORTFM_OPEN void Open() override {}
};

static_assert(AUTORTFM_MODE_OF(&Base::Enabled) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&Base::Disabled) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&Base::Open) == autortfm_mode_open);

static_assert(AUTORTFM_MODE_OF(&Derived::Enabled) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&Derived::Disabled) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&Derived::Open) == autortfm_mode_open);

// AUTORTFM_MODE_OF_CALL on a virtual call expression resolves the named
// overload (the static dispatch target) and reports that method's
// declared mode. The dynamic type is irrelevant here.
void Test(Base& B)
{
    static_assert(AUTORTFM_MODE_OF_CALL(B.Enabled()) == autortfm_mode_enable);
    static_assert(AUTORTFM_MODE_OF_CALL(B.Disabled()) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF_CALL(B.Open()) == autortfm_mode_open);
}
