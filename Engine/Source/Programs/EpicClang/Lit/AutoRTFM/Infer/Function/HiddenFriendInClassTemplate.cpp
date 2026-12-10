// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options

// Tests that a hidden friend function defined inline in a class template
// defaults to infer mode. Per the C++ standard, a friend defined inline in
// a class has namespace scope (its semantic parent is the enclosing
// namespace, not the class), so a semantic-only ancestry walk would miss
// the class. AutoRTFM walks lexical+semantic ancestry so that the friend
// is recognised as living inside the class template, and its mode adapts
// to the instantiation.

#include "AutoRTFM.h"

struct AUTORTFM_DISABLE DisabledKey
{
    static bool IsInvalid(int) { return false; }
};

template <typename Key>
struct Container
{
    struct Iterator
    {
        Iterator(const Container&) { Key::IsInvalid(0); }
    };

    // Hidden friend defined inline. Its semantic parent (per the C++
    // standard) is the enclosing namespace, but its lexical parent is
    // Container<Key>. AutoRTFM must use lexical ancestry to detect it
    // as in-template-context and default to infer.
    friend Iterator begin(const Container& c) { return Iterator(c); }
};

// Container<DisabledKey>::Iterator infers to disable (calls IsInvalid).
// The hidden friend begin() infers to disable (calls Iterator's ctor).
// The error appears at the Caller's begin() call - not inside the template body.
// CHECK:      error:{{.*}}call to AutoRTFM-disabled function
// CHECK:      via AutoRTFM-inferred function 'begin'
// CHECK:      via AutoRTFM-inferred constructor 'Iterator'
extern "C" void Caller()
{
    Container<DisabledKey> c;
    auto it = begin(c);
}
