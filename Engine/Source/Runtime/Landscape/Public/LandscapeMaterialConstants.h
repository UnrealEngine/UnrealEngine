// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"

#define UE_API LANDSCAPE_API

namespace UE::Landscape
{
	/** Name of the weightmap layer that holds landscape visibility (holes), and of the material parameter that samples it. */
	UE_API FName GetVisibilityLayerName();

	/** Most grass types a landscape material can output. LandscapeGrassWeight.usf packs grass weights for exactly this many. */
	inline constexpr int32 MaxGrassTypes = 32;
}

#undef UE_API
