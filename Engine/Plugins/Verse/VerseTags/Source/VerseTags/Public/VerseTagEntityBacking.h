// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#define UE_API VERSETAGS_API

namespace VerseTags
{
	// Whether tagged actors migrate to entity-backed tags at world begin play (eager) or on their first
	// `has_tags` mutation (lazy, the default). Eager costs about four UObjects per tagged actor on the server.
	// Latched at world start from "VerseTags.EagerEntityBacking"; changing it mid-session would split actors
	// across both tag indices. FORT-1140022 tracks whether eager becomes the permanent behaviour.
	UE_API bool IsEagerEntityBackingEnabled();
}

#undef UE_API
