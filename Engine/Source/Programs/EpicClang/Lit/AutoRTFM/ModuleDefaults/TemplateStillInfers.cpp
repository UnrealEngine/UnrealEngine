// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo enable ModuleUnderTest %/S > %t.adm
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=CallsTemplateWithEnabledFunctor
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=CallsTemplateWithEnabledFunctor
// RUN: not clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=CallsTemplateWithEnabledFunctor

// In a module that defaults to AUTORTFM_ENABLE, an unannotated function in a
// template context infers its mode from the types it is instantiated with.

#include "AutoRTFM.h"

struct EnabledFunctor
{
	void operator()() const {}
};

struct AUTORTFM_DISABLE DisabledFunctor
{
	void operator()() const {}
};

template<typename FunctorType> void CallFunctor(FunctorType Functor)
{
	Functor();
}

static_assert(AutoRTFM::CallMode<EnabledFunctor> == autortfm_mode_enable);
static_assert(AutoRTFM::CallMode<DisabledFunctor> == autortfm_mode_disable);

AUTORTFM_ENABLE void CallsTemplateWithEnabledFunctor()
{
	CallFunctor(EnabledFunctor{});
}

AUTORTFM_ENABLE void CallsTemplateWithDisabledFunctor()
{
	// CHECK: TemplateStillInfers.cpp{{[:(]}}[[# @LINE + 2]]{{[:,]}}{{[0-9]+}}{{.?}}: error: call to AutoRTFM-disabled function 'CallFunctor<DisabledFunctor>' from AutoRTFM-enabled function 'CallsTemplateWithDisabledFunctor'
	// CHECK: TemplateStillInfers.cpp{{[:(]}}[[# @LINE - 16]]{{[:,]}}{{[0-9]+}}{{.?}}: note: via AutoRTFM-inferred function 'CallFunctor<DisabledFunctor>'
	CallFunctor(DisabledFunctor{});
}
