// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo enable ModuleUnderTest %/S > %t.adm
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_aarch64_options -S -emit-llvm -O0 -o - %s
// RUN: clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s

// An unannotated explicit specialization nested in a class takes the mode of
// the class's AutoRTFM attribute. This holds for a member function template
// specialized inside the class or outside it, and for a member class template
// specialized outside it.

#include "AutoRTFM.h"

struct AUTORTFM_DISABLE DisabledOuter
{
	template<typename T> void SpecializedOutside(T) {}

	template<typename T> void SpecializedInside(T) {}
	template<> void SpecializedInside<int>(int) {}

	template<typename T> struct Nested
	{
		void Get() {}
	};
};

template<> void DisabledOuter::SpecializedOutside<int>(int) {}

template<> struct DisabledOuter::Nested<int>
{
	void Get() {}
};

AUTORTFM_DISABLE void CheckModes()
{
	DisabledOuter Outer;
	DisabledOuter::Nested<int> Nested;
	static_assert(AUTORTFM_MODE_OF_CALL(Outer.SpecializedOutside(1)) == autortfm_mode_disable);
	static_assert(AUTORTFM_MODE_OF_CALL(Outer.SpecializedInside(1)) == autortfm_mode_disable);
	static_assert(AUTORTFM_MODE_OF_CALL(Nested.Get()) == autortfm_mode_disable);
}
