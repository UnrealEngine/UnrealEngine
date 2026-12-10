// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s

// AutoRTFM::UnreachableIfClosed() at the top of an enable destructor makes the
// whole body open-only, including the implicit destruction of base and member
// subobjects that runs at destructor exit. Those subobject destructor calls are
// therefore guaranteed open, so the validator must allow them even when a
// subobject's destructor is AutoRTFM-disabled - exactly as it already does for
// a disabled local or temporary object destroyed downstream of the trap.

#include "AutoRTFM.h"

struct DisabledMember
{
    AUTORTFM_DISABLE ~DisabledMember();
};

struct Host
{
    DisabledMember Member;
    ~Host();
};

// The trap proves ~Host never runs in a closed transaction, so destroying the
// disabled Member at exit is open-only and must not be flagged as an
// enabled-to-disabled call.
Host::~Host()
{
    AutoRTFM::UnreachableIfClosed();
}
