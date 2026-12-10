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

struct ExplicitDestructorDisabled
{
    AUTORTFM_DISABLE ~ExplicitDestructorDisabled();
};
static_assert(AUTORTFM_MODE_OF(ExplicitDestructorDisabled) == autortfm_mode_enable);
static_assert(AutoRTFM::DestructorMode<ExplicitDestructorDisabled> == autortfm_mode_disable);

struct ExplicitDestructorDefaultEnabled
{
    ~ExplicitDestructorDefaultEnabled();
};
static_assert(AUTORTFM_MODE_OF(ExplicitDestructorDefaultEnabled) == autortfm_mode_enable);
static_assert(AutoRTFM::DestructorMode<ExplicitDestructorDefaultEnabled> == autortfm_mode_enable);

struct AUTORTFM_DISABLE ExplicitDestructorExplicitEnabled
{
    AUTORTFM_ENABLE ~ExplicitDestructorExplicitEnabled();
};
static_assert(AUTORTFM_MODE_OF(ExplicitDestructorExplicitEnabled) == autortfm_mode_disable);
static_assert(AutoRTFM::DestructorMode<ExplicitDestructorExplicitEnabled> == autortfm_mode_enable);

struct AUTORTFM_DISABLE ImplicitDestructorDisabled
{
};
static_assert(AUTORTFM_MODE_OF(ImplicitDestructorDisabled) == autortfm_mode_disable);
static_assert(AutoRTFM::DestructorMode<ImplicitDestructorDisabled> == autortfm_mode_disable);

struct ImplicitDestructorDefaultEnabled
{
};
static_assert(AUTORTFM_MODE_OF(ImplicitDestructorDefaultEnabled) == autortfm_mode_enable);
static_assert(AutoRTFM::DestructorMode<ImplicitDestructorDefaultEnabled> == autortfm_mode_enable);

static_assert(AutoRTFM::DestructorMode<int> == autortfm_mode_enable);
static_assert(AutoRTFM::DestructorMode<bool> == autortfm_mode_enable);
static_assert(AutoRTFM::DestructorMode<void*> == autortfm_mode_enable);
