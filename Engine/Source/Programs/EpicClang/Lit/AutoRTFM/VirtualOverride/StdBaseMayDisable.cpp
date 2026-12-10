// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=error:
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=error:
// RUN: not clang-cl %windows_options -fautortfm -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=error:

// A virtual function in the std:: namespace behaves as if it carried
// AUTORTFM_OVERRIDE_MAY_DISABLE, so any override of it may be AUTORTFM_DISABLE.
// This holds for an override in the std:: namespace or outside it, whether its
// mode is inferred or explicit, and for an override further down the chain. A
// virtual outside the std:: namespace still rejects an AUTORTFM_DISABLE
// override.

#include "AutoRTFM.h"

struct AUTORTFM_DISABLE DisabledType
{
	~DisabledType();
};

namespace std
{
	struct HolderBase
	{
		virtual void Destroy() noexcept = 0;
		virtual ~HolderBase();
	};

	template<typename T> struct Holder : HolderBase
	{
		T Value;
		void Destroy() noexcept override { Value.~T(); }
	};

	struct ExplicitlyDisabledHolder : HolderBase
	{
		AUTORTFM_DISABLE void Destroy() noexcept override {}
	};
}

struct UserHolder : std::HolderBase
{
	AUTORTFM_DISABLE void Destroy() noexcept override {}
};

struct DerivedUserHolder : UserHolder
{
	AUTORTFM_DISABLE void Destroy() noexcept override {}
};

struct NonStdBase
{
	virtual void Destroy() {}
};

struct NonStdOverride : NonStdBase
{
	// CHECK: StdBaseMayDisable.cpp{{[:(]}}[[# @LINE + 1]]{{[:,]}}{{[0-9]+}}{{\)?}}: error: function 'Destroy' has AutoRTFM mode AUTORTFM_DISABLE but overrides function which has mode AUTORTFM_ENABLE
	AUTORTFM_DISABLE void Destroy() override {}
};

AUTORTFM_DISABLE std::HolderBase* MakeHolders()
{
	new std::ExplicitlyDisabledHolder();
	new UserHolder();
	new DerivedUserHolder();
	new NonStdOverride();
	return new std::Holder<DisabledType>();
}
