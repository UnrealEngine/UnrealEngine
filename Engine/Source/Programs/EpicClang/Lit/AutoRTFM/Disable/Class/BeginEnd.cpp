// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

#include "AutoRTFM.h"

// CHECK-NOT: IS_CALLED_IN_CLOSED
extern "C" void IS_CALLED_IN_CLOSED();
static UE_AUTORTFM_FORCENOINLINE void Callee()
{
	if (autortfm_is_closed()) { IS_CALLED_IN_CLOSED(); }
}

AUTORTFM_DISABLE_BEGIN

class Class
{
public:
    Class();
    Class(const Class&);
    Class(Class&&);
    ~Class();
    void NonStatic();
    void Const() const;
    static void Static();
};

AUTORTFM_DISABLE_END

Class::Class()
{
    Callee();
}

Class::Class(const Class&)
{
    Callee();
}

Class::Class(Class&&)
{
    Callee();
}

Class::~Class()
{
    Callee();
}

void Class::NonStatic()
{
    Callee();
}

void Class::Const() const
{
    Callee();
}

void Class::Static()
{
    Callee();
}
