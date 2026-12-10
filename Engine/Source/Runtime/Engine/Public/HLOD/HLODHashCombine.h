// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// The pre-existing Core HashCombineFast formula, frozen here for HLOD code that persists the
// combined hash to disk - e.g. UHLODProxy::GenerateKeyForActor()'s ALODActor::Key, or HLOD actor
// names/package paths under the legacy wp.Editor.HLOD.UseLegacy32BitNameHash path. Core's
// HashCombineFast is documented as being for values that "don't leave the running process" and is
// free to change its mixing at any time (it did, in CL 55267603); using it directly for these
// persisted values would invalidate existing saved data every time Core's mixing changes. Use this
// instead anywhere an HLOD hash must remain stable across engine versions.
constexpr uint32 HLODPersistentHashCombine(uint32 A, uint32 B)
{
	return A ^ (B + 0x9e3779b9 + (A << 6) + (A >> 2));
}
