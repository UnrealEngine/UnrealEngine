// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Misc/EnumClassFlags.h"

namespace UE::Ava
{

/** The requested features for the material container to apply */
enum class EMaterialBridgeRequestedFeatures : uint8
{
	/** No requested features */
	None,

	/** Set the material container to support translucent materials */
	Translucency,
};
ENUM_CLASS_FLAGS(EMaterialBridgeRequestedFeatures);

} // UE::Ava
