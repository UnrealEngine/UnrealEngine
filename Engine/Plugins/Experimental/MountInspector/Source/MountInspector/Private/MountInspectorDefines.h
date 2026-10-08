// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoDispatcherDebugInfo.h"

/** Set to 0 to change the inspector to be read-only and disable actions. */
#ifndef UE_MOUNTINSPECTOR_INTERACTIVE
	#define UE_MOUNTINSPECTOR_INTERACTIVE UE_WITH_IODISPATCHER_DEBUG_INFO
#endif // UE_MOUNTINSPECTOR_INTERACTIVE

/**
 * SlateIM renderer: 1 = native table scrolling (mouse wheel, scrollbar), 0 = paging (gamepad-safe).
 * Scrolling only follows gamepad selection once SlateIM::ScrollTableRowIntoView exists.
 */
#ifndef UE_MOUNTINSPECTOR_SLATEIM_SCROLL
	#define UE_MOUNTINSPECTOR_SLATEIM_SCROLL PLATFORM_DESKTOP
#endif // UE_MOUNTINSPECTOR_SLATEIM_SCROLL
