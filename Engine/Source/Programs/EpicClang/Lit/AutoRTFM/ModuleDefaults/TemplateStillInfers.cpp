// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: echo disable ModuleUnderTest %/S > %t.adm
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=CallsTemplateWithEnabledFunctor
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=CallsTemplateWithEnabledFunctor
// RUN: not clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=CallsTemplateWithEnabledFunctor

// A module's published default fills in the mode of a declaration nothing else
// decides. It does not displace the heuristic that makes an unannotated function
// in a template context infer its mode.

#include "AutoRTFM.h"

struct AUTORTFM_ENABLE EnabledFunctor
{
	void operator()() const {}
};

struct FunctorDefaultedToDisable
{
	void operator()() const {}
};

template<typename FunctorType> void CallFunctor(FunctorType Functor)
{
	Functor();
}

static_assert(AutoRTFM::CallMode<EnabledFunctor> == autortfm_mode_enable);
static_assert(AutoRTFM::CallMode<FunctorDefaultedToDisable> == autortfm_mode_disable);

AUTORTFM_ENABLE void CallsTemplateWithEnabledFunctor()
{
	CallFunctor(EnabledFunctor{});
}

AUTORTFM_ENABLE void CallsTemplateWithDefaultedFunctor()
{
	CallFunctor(FunctorDefaultedToDisable{});
}

// CHECK: error: call to AutoRTFM-disabled function 'CallFunctor<FunctorDefaultedToDisable>' from AutoRTFM-enabled function 'CallsTemplateWithDefaultedFunctor'
// CHECK: note: via AutoRTFM-inferred function 'CallFunctor<FunctorDefaultedToDisable>'
// CHECK: note: AUTORTFM_DISABLE is the default AutoRTFM mode for module 'ModuleUnderTest'
