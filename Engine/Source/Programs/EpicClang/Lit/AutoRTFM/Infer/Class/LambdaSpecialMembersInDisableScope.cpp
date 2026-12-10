// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s

// A lambda's implicit special members (copy ctor, move ctor, destructor, 
// copy / move assignment, conversion-to-function-pointer)
// default to infer, NOT to whatever the enclosing scope is.

#include "AutoRTFM.h"

template <typename FunctorType>
void ImplicitlyEnabledLambda(AUTORTFM_IMPLICIT_ENABLE const FunctorType& F)  // enables F's call op
{
    F();
}

template <typename FunctorType>
void Copy(const FunctorType& F)
{
    FunctorType Copy(F);  // invokes F's copy constructor
}

AUTORTFM_DISABLE void DisabledFunction()
{
    int Captured = 0;
    auto Lambda = [&](float) { Captured++; };

    // The captures are reference-only here, so the implicit copy ctor
    // is trivial; its body has no disabled callees, so it resolves to
    // enable. The ImplicitlyEnabledLambda call below must compile clean.
    ImplicitlyEnabledLambda([&] {
        Copy(Lambda);
    });
}
