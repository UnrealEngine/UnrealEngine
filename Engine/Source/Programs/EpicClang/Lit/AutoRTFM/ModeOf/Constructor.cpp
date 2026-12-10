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

struct ExplicitConstructors
{
    AUTORTFM_DISABLE ExplicitConstructors();
    ExplicitConstructors(int);
};
static_assert(AUTORTFM_MODE_OF(ExplicitConstructors) == autortfm_mode_enable);
static_assert(AutoRTFM::ConstructorMode<ExplicitConstructors> == autortfm_mode_disable);
static_assert(AutoRTFM::ConstructorMode<ExplicitConstructors, int> == autortfm_mode_enable);

struct AUTORTFM_DISABLE ExplicitConstructorExplicitEnabled
{
    AUTORTFM_ENABLE ExplicitConstructorExplicitEnabled();
};
static_assert(AUTORTFM_MODE_OF(ExplicitConstructorExplicitEnabled) == autortfm_mode_disable);
static_assert(AutoRTFM::ConstructorMode<ExplicitConstructorExplicitEnabled> == autortfm_mode_enable);

struct AUTORTFM_DISABLE ImplicitConstructorDisabled
{
};
static_assert(AUTORTFM_MODE_OF(ImplicitConstructorDisabled) == autortfm_mode_disable);
static_assert(AutoRTFM::ConstructorMode<ImplicitConstructorDisabled> == autortfm_mode_disable);

struct ImplicitConstructorDefaultEnabled
{
};
static_assert(AUTORTFM_MODE_OF(ImplicitConstructorDefaultEnabled) == autortfm_mode_enable);
static_assert(AutoRTFM::ConstructorMode<ImplicitConstructorDefaultEnabled> == autortfm_mode_enable);

static_assert(AutoRTFM::ConstructorMode<int> == autortfm_mode_enable);
static_assert(AutoRTFM::ConstructorMode<bool> == autortfm_mode_enable);
static_assert(AutoRTFM::ConstructorMode<void*> == autortfm_mode_enable);
