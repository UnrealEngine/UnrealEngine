// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by PrecompiledHeaderExternalMapping.cpp.

#pragma once

#include "AutoRTFM.h"

// C linkage so the name an external mapping has to match is the same on every
// target, which lets one mappings file serve all of the RUN lines.
//
// Explicitly AUTORTFM_INFER with a body that reaches nothing disabled, so the
// prefix resolves it to enable and, because a declaration cannot reproduce an
// inferred answer, writes that mode onto the declaration.
extern "C" AUTORTFM_INFER inline void SettlesToEnable()
{
}
