// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

/**
 * Canonical names for UE.DebugDraw.* console variables.
 *
 * Single namespace prefix for the entire DebugDraw module so external references (Editor Preferences mirroring, scripts, layout configs) all match.
 */
namespace UE::DebugDraw::CVarNames
{
	// Capacity / primary-toggle (DebugDrawModule.cpp).
	inline constexpr const TCHAR* MaxLines = TEXT("UE.DebugDraw.MaxLines");
	inline constexpr const TCHAR* MaxTriangles = TEXT("UE.DebugDraw.MaxTriangles");
	inline constexpr const TCHAR* Enabled = TEXT("UE.DebugDraw.Enabled");
	inline constexpr const TCHAR* AutoShrink = TEXT("UE.DebugDraw.AutoShrink");

	// Render-state knobs (DebugDrawViewExtension.cpp).
	inline constexpr const TCHAR* SortTranslucent = TEXT("UE.DebugDraw.SortTranslucent");

	// Per-shape quality knobs.
	inline constexpr const TCHAR* SegmentMultiplier = TEXT("UE.DebugDraw.SegmentMultiplier");
	inline constexpr const TCHAR* TransparencyEnabled = TEXT("UE.DebugDraw.TransparencyEnabled");
	inline constexpr const TCHAR* WorldDepthEnabled = TEXT("UE.DebugDraw.WorldDepthEnabled");
	inline constexpr const TCHAR* SolidOutline = TEXT("UE.DebugDraw.SolidOutline");
}
