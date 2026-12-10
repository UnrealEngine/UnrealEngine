// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by PrecompiledHeaderVirtualOverride.cpp,
// which also compiles it directly so the two paths can be compared.

#pragma once

#include "AutoRTFM.h"

struct FBase
{
	// Declared AUTORTFM_INFER with no body here, so the precompiled header
	// cannot decide it. The translation unit that consumes the header defines
	// it, and only then is there anything for the override below to conflict
	// with.
	AUTORTFM_INFER virtual void Act();

	virtual ~FBase() {}
};

struct FDerived : FBase
{
	// A disabled override. Whether this is legal turns entirely on the base's
	// mode: legal against a disable, open or internal base, and a runtime crash
	// against an enable one, which is what the base resolves to once its body
	// arrives.
	AUTORTFM_DISABLE void Act() override {}
};
