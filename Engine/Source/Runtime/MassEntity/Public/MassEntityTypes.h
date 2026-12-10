// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
// HEADER_UNIT_SKIP - Deprecated
#include "Misc/CoreMiscDefines.h"
UE_DEPRECATED_HEADER(5.9, "MassEntityTypes.h has been dissolved into the MassCore module: the archetype-domain types "
	"live in Mass/ArchetypeCompositionTypes.h and the LogMass category and Mass stats in MassLogging.h. "
	"Include those from MassCore and add a MassCore dependency to your .Build.cs.")
#include "Mass/ArchetypeCompositionTypes.h"
#include "MassLogging.h"
#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8
#include "Subsystems/Subsystem.h"
#endif // UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8
