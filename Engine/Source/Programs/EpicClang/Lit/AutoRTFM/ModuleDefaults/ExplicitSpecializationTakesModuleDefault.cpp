// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo enable ModuleUnderTest %/S > %t.adm
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=error:
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=error:
// RUN: not clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=error:

// An unannotated explicit specialization takes the default mode of the module it
// was written in rather than inferring its mode. In a module that defaults to
// AUTORTFM_ENABLE, one whose body calls a disabled function is therefore
// enabled, and the call is rejected. This holds for a specialized function
// template, a specialized member of a class template, a specialized member
// template of a class template and the members of a specialized class template.
// An implicit instantiation, or a class-scope explicit specialization
// instantiated with its enclosing class template, infers AUTORTFM_DISABLE from
// the same call.

#include "AutoRTFM.h"

AUTORTFM_DISABLE void Disabled();

template<typename T> void Primary(T) { Disabled(); }
// CHECK-DAG: ExplicitSpecializationTakesModuleDefault.cpp{{[:(]}}[[# @LINE + 1]]{{[:,]}}{{[0-9]+}}{{\)?}}: error: call to AutoRTFM-disabled function 'Disabled' from AutoRTFM-enabled function 'Primary<int>'
template<> void Primary<int>(int) { Disabled(); }

template<typename T> struct Box
{
	void Get() { Disabled(); }
};
template<> struct Box<int>
{
	// CHECK-DAG: ExplicitSpecializationTakesModuleDefault.cpp{{[:(]}}[[# @LINE + 1]]{{[:,]}}{{[0-9]+}}{{\)?}}: error: call to AutoRTFM-disabled function 'Disabled' from AutoRTFM-enabled {{.*}}'Get'
	void Get() { Disabled(); }
};

template<typename T> struct Holder
{
	void Run() { Disabled(); }
};
// CHECK-DAG: ExplicitSpecializationTakesModuleDefault.cpp{{[:(]}}[[# @LINE + 1]]{{[:,]}}{{[0-9]+}}{{\)?}}: error: call to AutoRTFM-disabled function 'Disabled' from AutoRTFM-enabled {{.*}}'Run'
template<> void Holder<int>::Run() { Disabled(); }

template<typename T> struct Outer
{
	template<typename U> void Member(U) { Disabled(); }
};
// CHECK-DAG: ExplicitSpecializationTakesModuleDefault.cpp{{[:(]}}[[# @LINE + 1]]{{[:,]}}{{[0-9]+}}{{\)?}}: error: call to AutoRTFM-disabled function 'Disabled' from AutoRTFM-enabled {{.*}}'Member<int>'
template<> template<> void Outer<int>::Member<int>(int) { Disabled(); }

template<typename T> struct ClassScope
{
	template<typename U> void ScopedMember(U) {}
	template<> void ScopedMember<int>(int) { Disabled(); }
};

AUTORTFM_DISABLE void DisabledCaller()
{
	Primary(1.0f);
	Box<float>{}.Get();
	Holder<float>{}.Run();
	Outer<float>{}.Member(1.0f);
	ClassScope<float>{}.ScopedMember(1);
}
