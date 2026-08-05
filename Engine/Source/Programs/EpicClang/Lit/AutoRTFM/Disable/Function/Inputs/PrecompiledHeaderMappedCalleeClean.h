// Copyright Epic Games, Inc. All Rights Reserved.

// Compiled into a precompiled header by
// PrecompiledHeaderMappingOnlyInPrefix.cpp. The same mapped function as
// PrecompiledHeaderMappedCallee.h with nothing that calls it, so the build of the
// precompiled header succeeds and there is a file to consume.

#pragma once

#include "AutoRTFM.h"

extern "C" AUTORTFM_INFER inline void Mapped()
{
}
