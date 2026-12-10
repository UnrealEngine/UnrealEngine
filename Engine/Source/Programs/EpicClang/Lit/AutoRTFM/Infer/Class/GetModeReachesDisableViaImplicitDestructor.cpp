// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s

// The implicit destructor of an AUTORTFM_INFER class is synthesized on demand
// and its call edges are gathered lazily, but a function that destroys such an
// object still transitively calls that destructor. __autortfm_get_mode must
// account for it when resolving the querying function's mode.
//
// Destroying a local Outer runs Outer's implicit destructor, which destroys the
// Inner member and so calls the disabled ~Inner. Holder therefore reaches
// disabled code and resolves to disable.

#include "AutoRTFM.h"

struct Inner
{
    AUTORTFM_DISABLE ~Inner() {}
};

struct AUTORTFM_INFER Outer
{
    Inner Member;
};

AUTORTFM_INFER void Holder() { Outer O; }

static_assert(AUTORTFM_MODE_OF(&Holder) == autortfm_mode_disable,
              "AUTORTFM_INFER reaching a disabled destructor through an "
              "implicit subobject destructor resolves to disable");
