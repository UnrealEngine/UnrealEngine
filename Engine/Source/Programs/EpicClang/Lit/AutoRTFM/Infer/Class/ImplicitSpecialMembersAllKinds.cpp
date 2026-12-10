// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options

// Disabled-member propagation reaches every kind of implicit
// (compiler-synthesized) special member of an AUTORTFM_INFER class: default
// constructor, copy constructor, move constructor, destructor, and the copy
// and move assignment operators. Each Caller_* below invokes exactly one of
// them, and each must be reported.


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

// CHECK: error:{{.*}}call to AutoRTFM-disabled default constructor 'Outer' from AutoRTFM-enabled function 'Caller_Default'
// CHECK: note:{{.*}}via AutoRTFM-inferred default constructor 'Outer'
// CHECK: error:{{.*}}call to AutoRTFM-disabled destructor '~Outer' from AutoRTFM-enabled function 'Caller_Default'
// CHECK: note:{{.*}}via AutoRTFM-inferred destructor '~Outer'
extern "C" void Caller_Default()
{
    Outer O;
}

// CHECK: error:{{.*}}call to AutoRTFM-disabled copy constructor 'Outer' from AutoRTFM-enabled function 'Caller_Copy'
// CHECK: note:{{.*}}via AutoRTFM-inferred copy constructor 'Outer'
// CHECK: error:{{.*}}call to AutoRTFM-disabled destructor '~Outer' from AutoRTFM-enabled function 'Caller_Copy'
// CHECK: note:{{.*}}via AutoRTFM-inferred destructor '~Outer'
extern "C" void Caller_Copy(const Outer& Src)
{
    Outer Copy(Src);
}

// CHECK: error:{{.*}}call to AutoRTFM-disabled move constructor 'Outer' from AutoRTFM-enabled function 'Caller_Move'
// CHECK: note:{{.*}}via AutoRTFM-inferred move constructor 'Outer'
// CHECK: error:{{.*}}call to AutoRTFM-disabled destructor '~Outer' from AutoRTFM-enabled function 'Caller_Move'
// CHECK: note:{{.*}}via AutoRTFM-inferred destructor '~Outer'
extern "C" void Caller_Move(Outer&& Src)
{
    Outer Moved(static_cast<Outer&&>(Src));
}

// CHECK: error:{{.*}}call to AutoRTFM-disabled copy assignment operator 'operator=' from AutoRTFM-enabled function 'Caller_CopyAssign'
// CHECK: note:{{.*}}via AutoRTFM-inferred copy assignment operator 'operator='
extern "C" void Caller_CopyAssign(Outer& Dst, const Outer& Src)
{
    Dst = Src;
}

// CHECK: error:{{.*}}call to AutoRTFM-disabled move assignment operator 'operator=' from AutoRTFM-enabled function 'Caller_MoveAssign'
// CHECK: note:{{.*}}via AutoRTFM-inferred move assignment operator 'operator='
extern "C" void Caller_MoveAssign(Outer& Dst, Outer&& Src)
{
    Dst = static_cast<Outer&&>(Src);
}

// CHECK: 8 errors generated.
