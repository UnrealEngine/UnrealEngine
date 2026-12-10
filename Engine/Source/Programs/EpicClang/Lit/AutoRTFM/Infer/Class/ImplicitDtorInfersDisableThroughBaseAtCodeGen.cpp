// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s

// An AUTORTFM_INFER implicit (or defaulted) derived-class destructor whose only
// path to disabled code is through a base-class subobject destructor must infer
// to disable, exactly like that base does. Here ~Derived runs ~Base at exit,
// and ~Base destroys a member whose destructor is disabled, so the whole
// hierarchy reaches disabled code and every destructor in it resolves to
// disable. Destroying a Derived from a disabled function is then disable calling
// disable so this compiles cleanly.
//
// This must drive full CodeGen, not just -fsyntax-only. The mode of a function
// is a property of the source and must be identical either way, but the bug
// this guards against only appeared under CodeGen. The base's user-declared
// destructor body is a pending template instantiation when CodeGen first
// queries the derived destructor's mode, so the base mode reads as its
// indeterminate default (enable) and the derived destructor was wrongly frozen
// to enable, then flagged for calling its own disabled base. The caller is
// disabled so no legitimate diagnostic can fire, which leaves that spurious
// one as the only way this test can fail.

#include "AutoRTFM.h"

struct Leaf
{
    AUTORTFM_DISABLE ~Leaf() {}
};

// User-declared destructor body, holding a member whose destructor is disabled.
template <typename T>
struct Base
{
    T Member;
    ~Base() {}
};

// Implicit/defaulted derived destructor. It reaches disabled code only through
// the ~Base subobject destructor, never through a member or explicit call.
template <typename T>
struct Derived : Base<T>
{
    Derived() = default;
};

// Destroying a Derived<Leaf> runs ~Derived -> ~Base -> ~Leaf (disabled). The
// caller is disabled, so the only diagnostic that could fire is a spurious one
// from inside the destructor hierarchy itself.
AUTORTFM_DISABLE void DestroyFromDisabled()
{
    Derived<Leaf> D;
    (void)D;
}
