// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo disable ModuleUnderTest %/S > %t.adm
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -fsyntax-only -Xclang -verify %s
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_aarch64_options -fsyntax-only -Xclang -verify %s

#include "AutoRTFM/Defines.h"

#define ARG_MUST_BE_ENABLED [[clang::autortfm_arg_must_be_enabled]]

void ImplicitlyDisabledFn() {} // expected-note {{declaration of AutoRTFM-disabled function 'ImplicitlyDisabledFn' here}}
// expected-note@-1 {{AUTORTFM_DISABLE is the default AutoRTFM mode for module 'ModuleUnderTest'}}

AUTORTFM_ENABLE void ExplicitlyEnabledFn() {}

void RegisterStatic(ARG_MUST_BE_ENABLED void (*Fn)()); // expected-note {{parameter requiring an AutoRTFM-enabled callable declared here}}

template <typename FunctorType>
void RegisterLambda(ARG_MUST_BE_ENABLED FunctorType&& F); // expected-note {{parameter requiring an AutoRTFM-enabled callable declared here}}

void TestInDisabledModule()
{
    RegisterStatic(&ExplicitlyEnabledFn);
    RegisterLambda([] AUTORTFM_ENABLE {});

    RegisterStatic(&ImplicitlyDisabledFn); // expected-error {{cannot pass AutoRTFM-disabled function 'ImplicitlyDisabledFn' to parameter requiring an AutoRTFM-enabled callable}}
    // expected-note@-1 {{to fix, either mark the target function AUTORTFM_ENABLE}}
    // expected-note@-2 {{see Engine/Source/Runtime/AutoRTFM/Documentation/ModesAndAttributes.md}}

    RegisterLambda([]() {}); // expected-error {{cannot pass AutoRTFM-disabled lambda 'operator()' to parameter requiring an AutoRTFM-enabled callable}}
    // expected-note@-1 {{declaration of AutoRTFM-disabled lambda 'operator()' here}}
    // expected-note@-2 {{AUTORTFM_DISABLE is the default AutoRTFM mode for module 'ModuleUnderTest'}}
    // expected-note@-3 {{to fix, either mark the target function AUTORTFM_ENABLE}}
    // expected-note@-4 {{see Engine/Source/Runtime/AutoRTFM/Documentation/ModesAndAttributes.md}}
}
