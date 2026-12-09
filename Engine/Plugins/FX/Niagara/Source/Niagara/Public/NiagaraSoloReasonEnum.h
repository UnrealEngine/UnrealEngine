// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/EnumClassFlags.h"

// Used to determine why a system needs to run in solo mode
enum class ENiagaraSoloReason : uint16
{
	None							= 0,
	/** Requested explicitly through SetForceSolo rather than implied by any other state. */
	ForceSolo						= 1 << 0,
	/** The component is playing back a sim cache. */
	SimCache						= 1 << 1,
	/** The system asset requests a fixed tick delta. */
	FixedTickDelta					= 1 << 3,
	/** The component overrides one or more parameter collections. */
	ParameterCollectionOverrides	= 1 << 4,
	/** Activation is deferred waiting on compilation, world readiness or PSO precaching. */
	AwaitingActivation				= 1 << 5,
};
ENUM_CLASS_FLAGS(ENiagaraSoloReason)

NIAGARA_API FString LexToString(ENiagaraSoloReason Reasons);
