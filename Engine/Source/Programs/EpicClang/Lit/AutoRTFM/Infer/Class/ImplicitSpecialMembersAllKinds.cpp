// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options

// Verifies that disabled-member propagation works for every kind of
// implicit (compiler-synthesized) special member function on an
// AUTORTFM_INFER class: default constructor, copy constructor, move
// constructor, destructor, copy assignment operator, move assignment
// operator. RecordImplicitBodies has to fish each one out of the call
// graph and feed it through RecordFunctionBody so the synthesized
// member-init / member-call edges to disabled members participate in
// SCC infer resolution.
//
// Each Caller_* function invokes one specific synthesized special member.
// The diagnostic order is dictated by DenseMap iteration of the call
// graph, not source order, so the test uses CHECK-DAG to assert that
// every kind appears as the "via" note of some chain.

#include "AutoRTFM.h"

struct Inner
{
    AUTORTFM_DISABLE Inner();
    AUTORTFM_DISABLE Inner(const Inner&);
    AUTORTFM_DISABLE Inner(Inner&&);
    AUTORTFM_DISABLE ~Inner();
    AUTORTFM_DISABLE Inner& operator=(const Inner&);
    AUTORTFM_DISABLE Inner& operator=(Inner&&);
};

struct AUTORTFM_INFER Outer
{
    Inner Member;
};

// CHECK-DAG: via AutoRTFM-inferred default constructor 'Outer'
// CHECK-DAG: via AutoRTFM-inferred copy constructor 'Outer'
// CHECK-DAG: via AutoRTFM-inferred move constructor 'Outer'
// CHECK-DAG: via AutoRTFM-inferred destructor '~Outer'
// CHECK-DAG: via AutoRTFM-inferred copy assignment operator 'operator='
// CHECK-DAG: via AutoRTFM-inferred move assignment operator 'operator='

extern "C" void Caller_Default()
{
    Outer O;
}

extern "C" void Caller_Copy(const Outer& Src)
{
    Outer Copy(Src);
}

extern "C" void Caller_Move(Outer&& Src)
{
    Outer Moved(static_cast<Outer&&>(Src));
}

extern "C" void Caller_CopyAssign(Outer& Dst, const Outer& Src)
{
    Dst = Src;
}

extern "C" void Caller_MoveAssign(Outer& Dst, Outer&& Src)
{
    Dst = static_cast<Outer&&>(Src);
}
