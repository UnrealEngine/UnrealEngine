// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options

// When AUTORTFM_INFER on a class propagates to the implicit
// default constructor, and a class member has an AUTORTFM_DISABLE
// constructor, the implicit ctor must still infer to disable - because
// its synthesized body calls the disabled member ctor. Sema synthesizes
// the body at the first use site, RecordFunctionBody picks it up there,
// and SCC infer resolution resolves the implicit ctor to disable like
// any other infer function. The validator then flags an enable-mode caller.

#include "AutoRTFM.h"

struct Inner
{
    AUTORTFM_DISABLE Inner();
    AUTORTFM_DISABLE ~Inner();
};

struct AUTORTFM_INFER Outer
{
    Inner Member;
};

// Outer's implicit default constructor calls Inner::Inner() (disable),
// so the implicit ctor must resolve to disable. Calling it from enable
// must error.
// CHECK:      error:{{.*}}call to AutoRTFM-disabled
// CHECK:      via AutoRTFM-inferred default constructor 'Outer'
extern "C" void Caller()
{
    Outer O;
}
