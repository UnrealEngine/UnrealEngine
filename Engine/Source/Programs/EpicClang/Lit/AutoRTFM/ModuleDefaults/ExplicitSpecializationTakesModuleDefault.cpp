// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: echo disable ModuleUnderTest %/S > %t.adm
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=error:
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=error:
// RUN: not clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=error:

// An unannotated explicit specialization takes the default mode of the module it
// was written in rather than inferring its mode. This holds for a specialized
// function template, a specialized member of a class template and the members of
// a specialized class template, whatever the body calls and whether or not the
// TU has a body for it. A class-scope explicit specialization instantiated with
// its enclosing class template infers its mode.

#include "AutoRTFM.h"

void DisabledByModuleDefault();

template<typename T> void Primary(T) {}
template<> void Primary<int>(int) {}

template<typename T> void DeclaredOnly(T) {}
template<> void DeclaredOnly<int>(int);

template<typename T> struct Box
{
	void Get() {}
};
template<> struct Box<int>
{
	void Get() {}
};

template<typename T> struct Holder
{
	void Run() {}
};
template<> void Holder<int>::Run() {}

template<typename T> struct Outer
{
	template<typename U> void Member(U) {}
};
template<> template<> void Outer<int>::Member<int>(int) {}

template<typename T> struct ClassScope
{
	template<typename U> void ScopedMember(U) {}
	template<> void ScopedMember<int>(int) { T::Call(); }
};
struct AUTORTFM_ENABLE EnabledCallee
{
	static void Call() {}
};

template<typename T> void CallsDisabled(T) {}
template<> void CallsDisabled<int>(int)
{
	DisabledByModuleDefault();
}

AUTORTFM_DISABLE void DisabledCaller()
{
	CallsDisabled(1);
}

AUTORTFM_ENABLE void EnabledCaller()
{
	// These infer, and with empty bodies or enabled callees infer to enable.
	Primary(1.0f);
	Holder<float>{}.Run();
	Box<float>{}.Get();
	ClassScope<EnabledCallee>{}.ScopedMember(1);

	Primary(1);
	DeclaredOnly(1);
	Box<int>{}.Get();
	Holder<int>{}.Run();
	Outer<int>{}.Member(1);
}

// CHECK-DAG: error: call to AutoRTFM-disabled function 'Primary<int>' from AutoRTFM-enabled function 'EnabledCaller'
// CHECK-DAG: error: call to AutoRTFM-disabled function 'DeclaredOnly<int>' from AutoRTFM-enabled function 'EnabledCaller'
// CHECK-DAG: error: call to AutoRTFM-disabled {{.*}}'Get' from AutoRTFM-enabled function 'EnabledCaller'
// CHECK-DAG: error: call to AutoRTFM-disabled {{.*}}'Run' from AutoRTFM-enabled function 'EnabledCaller'
// CHECK-DAG: error: call to AutoRTFM-disabled {{.*}}'Member<int>' from AutoRTFM-enabled function 'EnabledCaller'
