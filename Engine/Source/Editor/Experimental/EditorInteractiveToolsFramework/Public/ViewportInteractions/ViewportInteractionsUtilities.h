// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

class UViewportInteractionsBehaviorSource;
class FEditorModeTools;

namespace UE::Editor::ViewportInteractions
{
/**
 * Convenience function to add "standard" movement interactions to the specified Viewport Interactions Behavior Source
 * e.g. Movement, Rotation, View Angle, Orbit, Panning, FOV, etc
 */
EDITORINTERACTIVETOOLSFRAMEWORK_API void AddDefaultCameraMovementInteractions(UViewportInteractionsBehaviorSource* InInteractionsBehaviorSource);

EDITORINTERACTIVETOOLSFRAMEWORK_API void AddDefaultDragToolsInteractions(UViewportInteractionsBehaviorSource* InInteractionsBehaviorSource);

/**
 * Returns true if the provided mode tools is valid and uses viewport interactions.
 */
EDITORINTERACTIVETOOLSFRAMEWORK_API bool UsesViewportInteractions(const FEditorModeTools* ModeTools);

}
