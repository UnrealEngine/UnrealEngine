// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo disable ModuleUnderTest %/S > %t.adm
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_aarch64_options -fsyntax-only %s
// RUN: clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode -fsyntax-only %s

// In a module that defaults to AUTORTFM_DISABLE, an unannotated function in a
// template context takes the module default rather than inferring its mode,
// whatever it is instantiated with. This holds for an implicit instantiation, an
// explicit instantiation, an `extern template` declaration, a member with no
// body in this TU, and a virtual member and its override.

#include "AutoRTFM.h"

struct EnabledType
{
};

template<typename T> struct Implicit
{
	void Run() {}
};

template<typename T> struct ExplicitlyInstantiated
{
	void Run() {}
};
template struct ExplicitlyInstantiated<EnabledType>;

template<typename T> struct ExternTemplate
{
	void Run() {}
};
extern template struct ExternTemplate<EnabledType>;

template<typename T> struct NoBody
{
	void Run();
};

template<typename T> struct VirtualBase
{
	virtual ~VirtualBase() {}
	virtual void Run() {}
};

template<typename T> struct VirtualOverride : VirtualBase<T>
{
	void Run() override {}
};

template<typename T> void FunctionTemplate(T) {}

AUTORTFM_DISABLE void CheckModes()
{
	EnabledType Value;
	Implicit<EnabledType> A;
	ExplicitlyInstantiated<EnabledType> B;
	ExternTemplate<EnabledType> C;
	NoBody<EnabledType> D;
	VirtualOverride<EnabledType> E;
	VirtualBase<EnabledType>& F = E;
	static_assert(AUTORTFM_MODE_OF_CALL(A.Run()) == autortfm_mode_disable);
	static_assert(AUTORTFM_MODE_OF_CALL(B.Run()) == autortfm_mode_disable);
	static_assert(AUTORTFM_MODE_OF_CALL(C.Run()) == autortfm_mode_disable);
	static_assert(AUTORTFM_MODE_OF_CALL(D.Run()) == autortfm_mode_disable);
	static_assert(AUTORTFM_MODE_OF_CALL(E.Run()) == autortfm_mode_disable);
	static_assert(AUTORTFM_MODE_OF_CALL(F.Run()) == autortfm_mode_disable);
	static_assert(AUTORTFM_MODE_OF_CALL(FunctionTemplate(Value)) == autortfm_mode_disable);
}
