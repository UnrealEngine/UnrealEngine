// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t.ll %s && FileCheck %s %filecheck_options --input-file=%t.ll

// An inline friend definition (`AUTORTFM_DISABLE friend void X(W) { ... }`)
// IS a valid attribute placement: the FunctionDecl produced by the
// inline-friend grammar carries the attribute, the function is its own
// canonical decl, and both mode resolution and CodeGen observe the
// attribute consistently. This regression test makes sure the
// "AUTORTFM_* must appear on the first declaration" diagnostic does not
// fire on this pattern, and that no closed clone is generated for the
// disabled inline friend.

#include "AutoRTFM.h"

// CHECK-NOT: IS_CALLED_IN_CLOSED
extern "C" void IS_CALLED_IN_CLOSED();
static UE_AUTORTFM_FORCENOINLINE void Callee()
{
    if (autortfm_is_closed()) { IS_CALLED_IN_CLOSED(); }
}

struct MyStruct
{
    // Inline friend definition with AUTORTFM_DISABLE prefix. The
    // FunctionDecl is its own canonical and carries the attribute.
    AUTORTFM_DISABLE friend void Method(MyStruct S)
    {
        Callee();
        (void)S;
    }
};

// Disabled function so the friend definition is emitted into IR without
// the validator complaining about an enable->disable call.
AUTORTFM_DISABLE void Function()
{
    MyStruct S{};
    Method(S);
}
