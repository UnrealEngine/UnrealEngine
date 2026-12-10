// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by PrecompiledHeaderMappingInPrefix.cpp,
// which also compiles it directly so the two paths can be compared.

#pragma once

#include "AutoRTFM.h"

// C linkage so the name the mappings file has to match is the same on every
// target. AUTORTFM_INFER over an empty body, so inference on its own would settle
// it as enable and only PrecompiledHeaderMappedCallee.aem can make it disable.
extern "C" AUTORTFM_INFER inline void Mapped()
{
}

// AutoRTFM-enabled by default, calling it unguarded. Legitimate but for the
// mapping, and a violation because of it.
inline void EnabledCaller()
{
	Mapped();
}
