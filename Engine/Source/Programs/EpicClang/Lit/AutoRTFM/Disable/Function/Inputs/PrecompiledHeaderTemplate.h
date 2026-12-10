// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by PrecompiledHeaderTemplate.cpp. One
// template, two specializations that must settle on opposite modes, with only
// the first of them settled while the precompiled header is produced.

#pragma once

#include "AutoRTFM.h"

struct FWithDisabled
{
	AUTORTFM_DISABLE void Act() {}
};

struct FWithEnabled
{
	void Act() {}
};

// Inferred from its callee, so the answer differs per specialization.
template <typename T>
inline void Dispatch()
{
	T{}.Act();
}

// Queues Dispatch<FWithDisabled> for instantiation, which the RUN lines drain
// with -fpch-instantiate-templates so that the prefix really does settle and
// stamp it. Disabled itself, so the call it makes is legitimate.
AUTORTFM_DISABLE inline void PrefixUse()
{
	Dispatch<FWithDisabled>();
}
