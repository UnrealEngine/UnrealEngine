// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "HAL/Platform.h"

class UToolMenu;
class UCharacterCameraTool;

/**
 * Populates a UToolMenu with the camera tool's controls, mirroring the reference camera-selection submenu:
 * a vertical Framing radio list, a Lens Presets row, a View section (focal length / field of view /
 * near & far clip planes / reset), and a distance-scaled-speed toggle. Built from native FToolMenuSection /
 * FToolMenuEntry so it inherits the viewport toolbar menu styling; every control writes back to the tool.
 *
 * Reusable across character editors — a host adds a dynamic submenu (FToolMenuEntry::InitDynamicEntry) whose
 * builder resolves its UCharacterCameraTool and calls FCharacterCameraToolMenu::PopulateMenu.
 */
struct FCharacterCameraToolMenu
{
	/** Adds the camera tool's sections/entries to InMenu. No-op if InTool is null. */
	static CHARACTEREDITTOOLSEDITOR_API void PopulateMenu(UToolMenu* InMenu, UCharacterCameraTool* InTool);
};
