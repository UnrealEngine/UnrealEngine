// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s

// AUTORTFM_INFER on a class propagates to all members via the lexical + semantic
// attribute walk - including the implicit default constructor,
// [copy|move] x [constructor|assignment], and destructor that the
// compiler may or may not synthesize depending on how the class is used.
// The user cannot write a body for these (they're compiler-generated), so
// the "infer must have a visible body" check must skip them.

#include "AutoRTFM.h"

struct AUTORTFM_INFER Inferred
{
    void operator()() const {}
};

template <typename T>
struct Templated
{
    Templated() = default;
    ~Templated() { Member(); }
    T Member{};
};

void Function()
{
    Templated<Inferred> Instance;
}
