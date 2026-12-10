// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll

// Tests that an explicit AUTORTFM_DISABLE on a class propagates to a hidden
// friend defined inline inside that class. Per the C++ standard, a friend
// defined inline in a class has namespace scope (its semantic parent is the
// enclosing namespace, not the class), so a semantic-only ancestry walk
// would miss the class. AutoRTFM walks lexical+semantic ancestry so that
// attributes on the enclosing class apply to the hidden friend the user
// wrote inside it.

#include "AutoRTFM.h"

// CHECK-NOT: IS_CALLED_IN_CLOSED
extern "C" void IS_CALLED_IN_CLOSED();
static UE_AUTORTFM_FORCENOINLINE void Callee()
{
    if (autortfm_is_closed()) { IS_CALLED_IN_CLOSED(); }
}

class AUTORTFM_DISABLE Class
{
public:
    // Hidden friend defined inline. Its semantic parent is the enclosing
    // namespace; only the lexical parent is Class. The lexical ancestry
    // walk picks up the AUTORTFM_DISABLE on Class.
    friend void HiddenFriend(const Class&) { Callee(); }
};

// Caller is itself disabled (inherits via the disabled-can-call-disabled
// rule, not via mode propagation). The interesting check is the body above:
// HiddenFriend must be disable, so Callee() never observes is_closed=true
// (verified by CHECK-NOT on IS_CALLED_IN_CLOSED). If lexical ancestry was
// missed, HiddenFriend would default to enable and we'd see the in-closed
// branch survive to IR.
AUTORTFM_DISABLE void Force()
{
    Class c;
    HiddenFriend(c);
}
