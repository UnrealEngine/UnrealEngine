// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s

#include "AutoRTFM.h"

template<int I>
class AUTORTFM_DISABLE Disabled
{
public:
    Disabled();
    Disabled(const Disabled&);
    Disabled(Disabled&&);
    ~Disabled();
    void NonStatic();
    void Const() const;
    static void Static();
};

AUTORTFM_DISABLE void CheckDisabled()
{
    Disabled<1> C;
    static_assert(AUTORTFM_MODE_OF_CALL(C.NonStatic()) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF_CALL(C.Const()) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF_CALL(Disabled<1>::Static()) == autortfm_mode_disable);
    static_assert(AutoRTFM::ConstructorMode<Disabled<1>, const Disabled<1>&> == autortfm_mode_disable);
    static_assert(AutoRTFM::ConstructorMode<Disabled<1>, Disabled<1>&&> == autortfm_mode_disable);
    static_assert(AutoRTFM::DestructorMode<Disabled<1>> == autortfm_mode_disable);
}

template<int I>
class AUTORTFM_DISABLE_IF((I&1) == 1) DisabledIf
{
public:
    DisabledIf();
    DisabledIf(const DisabledIf&);
    DisabledIf(DisabledIf&&);
    ~DisabledIf();
    void NonStatic();
    void Const() const;
    static void Static();
};

AUTORTFM_DISABLE void CheckDisabledIf()
{
    DisabledIf<0> C0;
    DisabledIf<1> C1;
    DisabledIf<2> C2;
    DisabledIf<3> C3;

    static_assert(AUTORTFM_MODE_OF_CALL(C0.NonStatic()) == autortfm_mode_enable);
    static_assert(AUTORTFM_MODE_OF_CALL(C0.Const()) == autortfm_mode_enable);
    static_assert(AUTORTFM_MODE_OF_CALL(DisabledIf<0>::Static()) == autortfm_mode_enable);
    static_assert(AutoRTFM::ConstructorMode<DisabledIf<0>, const DisabledIf<0>&> == autortfm_mode_enable);
    static_assert(AutoRTFM::ConstructorMode<DisabledIf<0>, DisabledIf<0>&&> == autortfm_mode_enable);
    static_assert(AutoRTFM::DestructorMode<DisabledIf<0>> == autortfm_mode_enable);

    static_assert(AUTORTFM_MODE_OF_CALL(C1.NonStatic()) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF_CALL(C1.Const()) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF_CALL(DisabledIf<1>::Static()) == autortfm_mode_disable);
    static_assert(AutoRTFM::ConstructorMode<DisabledIf<1>, const DisabledIf<1>&> == autortfm_mode_disable);
    static_assert(AutoRTFM::ConstructorMode<DisabledIf<1>, DisabledIf<1>&&> == autortfm_mode_disable);
    static_assert(AutoRTFM::DestructorMode<DisabledIf<1>> == autortfm_mode_disable);

    static_assert(AUTORTFM_MODE_OF_CALL(C2.NonStatic()) == autortfm_mode_enable);
    static_assert(AUTORTFM_MODE_OF_CALL(C2.Const()) == autortfm_mode_enable);
    static_assert(AUTORTFM_MODE_OF_CALL(DisabledIf<2>::Static()) == autortfm_mode_enable);
    static_assert(AutoRTFM::ConstructorMode<DisabledIf<2>, const DisabledIf<2>&> == autortfm_mode_enable);
    static_assert(AutoRTFM::ConstructorMode<DisabledIf<2>, DisabledIf<2>&&> == autortfm_mode_enable);
    static_assert(AutoRTFM::DestructorMode<DisabledIf<2>> == autortfm_mode_enable);

    static_assert(AUTORTFM_MODE_OF_CALL(C3.NonStatic()) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF_CALL(C3.Const()) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF_CALL(DisabledIf<3>::Static()) == autortfm_mode_disable);
    static_assert(AutoRTFM::ConstructorMode<DisabledIf<3>, const DisabledIf<3>&> == autortfm_mode_disable);
    static_assert(AutoRTFM::ConstructorMode<DisabledIf<3>, DisabledIf<3>&&> == autortfm_mode_disable);
    static_assert(AutoRTFM::DestructorMode<DisabledIf<3>> == autortfm_mode_disable);
}

