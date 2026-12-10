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

class Class
{
public:
    AUTORTFM_DISABLE void Disabled();
    void DefaultEnabled();
    AUTORTFM_ENABLE void ExplicitEnabled();
    AUTORTFM_OPEN void Open();
    AUTORTFM_INFER void Infer();
    AUTORTFM_DISABLE static void StaticDisabled();
    static void StaticEnabled();
};

static_assert(AUTORTFM_MODE_OF(&Class::Disabled) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&Class::DefaultEnabled) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&Class::ExplicitEnabled) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&Class::Open) == autortfm_mode_open);
static_assert(AUTORTFM_MODE_OF(&Class::Infer) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&Class::StaticDisabled) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&Class::StaticEnabled) == autortfm_mode_enable);

////////////////////////////////////////////////////////////////////////////////
// Template checks
////////////////////////////////////////////////////////////////////////////////
template<typename T>
constexpr bool TemplatedVariable =
    AUTORTFM_MODE_OF(&T::Disabled) == autortfm_mode_disable &&
    AUTORTFM_MODE_OF(&T::DefaultEnabled) == autortfm_mode_enable &&
    AUTORTFM_MODE_OF(&T::ExplicitEnabled) == autortfm_mode_enable &&
    AUTORTFM_MODE_OF(&T::Open) == autortfm_mode_open &&
    AUTORTFM_MODE_OF(&T::Infer) == autortfm_mode_enable &&
    AUTORTFM_MODE_OF(&T::StaticDisabled) == autortfm_mode_disable &&
    AUTORTFM_MODE_OF(&T::StaticEnabled) == autortfm_mode_enable;
static_assert(TemplatedVariable<Class>);

template<typename T>
bool TemplatedFunction()
{
    static_assert(AUTORTFM_MODE_OF(&T::Disabled) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF(&T::DefaultEnabled) == autortfm_mode_enable);
    static_assert(AUTORTFM_MODE_OF(&T::ExplicitEnabled) == autortfm_mode_enable);
    static_assert(AUTORTFM_MODE_OF(&T::Open) == autortfm_mode_open);
    static_assert(AUTORTFM_MODE_OF(&T::Infer) == autortfm_mode_enable);
    static_assert(AUTORTFM_MODE_OF(&T::StaticDisabled) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF(&T::StaticEnabled) == autortfm_mode_enable);
    return true;
}
bool InstantiateTemplatedFunction = TemplatedFunction<Class>();

template<typename T>
class TemplatedClass
{
    static_assert(AUTORTFM_MODE_OF(&T::Disabled) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF(&T::DefaultEnabled) == autortfm_mode_enable);
    static_assert(AUTORTFM_MODE_OF(&T::ExplicitEnabled) == autortfm_mode_enable);
    static_assert(AUTORTFM_MODE_OF(&T::Open) == autortfm_mode_open);
    static_assert(AUTORTFM_MODE_OF(&T::Infer) == autortfm_mode_enable);
    static_assert(AUTORTFM_MODE_OF(&T::StaticDisabled) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF(&T::StaticEnabled) == autortfm_mode_enable);
public:
    AUTORTFM_DISABLE void Disabled();
    void DefaultEnabled();
    AUTORTFM_ENABLE void ExplicitEnabled();
    AUTORTFM_OPEN void Open();
    AUTORTFM_INFER void Infer();
    AUTORTFM_DISABLE static void StaticDisabled();
    static void StaticEnabled();
};
TemplatedClass<Class> InstantiateTemplatedClass;

static_assert(AUTORTFM_MODE_OF(&TemplatedClass<Class>::Disabled) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&TemplatedClass<Class>::DefaultEnabled) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&TemplatedClass<Class>::ExplicitEnabled) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&TemplatedClass<Class>::Open) == autortfm_mode_open);
static_assert(AUTORTFM_MODE_OF(&TemplatedClass<Class>::Infer) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&TemplatedClass<Class>::StaticDisabled) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&TemplatedClass<Class>::StaticEnabled) == autortfm_mode_enable);

////////////////////////////////////////////////////////////////////////////////
// Propagation checks
////////////////////////////////////////////////////////////////////////////////
template<typename T>
class Propagate
{
public:
    AUTORTFM_DISABLE_IF(AUTORTFM_MODE_OF(&T::Disabled) == autortfm_mode_disable)        void Disabled();
    AUTORTFM_DISABLE_IF(AUTORTFM_MODE_OF(&T::DefaultEnabled) == autortfm_mode_disable)  void DefaultEnabled();
    AUTORTFM_DISABLE_IF(AUTORTFM_MODE_OF(&T::ExplicitEnabled) == autortfm_mode_disable) void ExplicitEnabled();
    AUTORTFM_DISABLE_IF(AUTORTFM_MODE_OF(&T::Open) == autortfm_mode_disable)            void Open();
    AUTORTFM_DISABLE_IF(AUTORTFM_MODE_OF(&T::Infer) == autortfm_mode_disable)           void Infer();
    AUTORTFM_DISABLE_IF(AUTORTFM_MODE_OF(&T::StaticDisabled) == autortfm_mode_disable)  static void StaticDisabled();
    AUTORTFM_DISABLE_IF(AUTORTFM_MODE_OF(&T::StaticEnabled) == autortfm_mode_disable)   static void StaticEnabled();
};
static_assert(AUTORTFM_MODE_OF(&Propagate<Class>::Disabled));
static_assert(AUTORTFM_MODE_OF(&Propagate<Class>::DefaultEnabled) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&Propagate<Class>::ExplicitEnabled) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&Propagate<Class>::Open) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&Propagate<Class>::Infer) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&Propagate<Class>::StaticDisabled));
static_assert(AUTORTFM_MODE_OF(&Propagate<Class>::StaticEnabled) == autortfm_mode_enable);
