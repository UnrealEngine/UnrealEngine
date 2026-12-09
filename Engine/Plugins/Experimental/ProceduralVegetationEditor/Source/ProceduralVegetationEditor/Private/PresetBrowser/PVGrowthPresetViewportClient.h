// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorViewportClient.h"

class FAdvancedPreviewScene;

/** Minimal viewport client for the Growth Preset Browser's selected-preset preview - no gizmo, orbit camera only. */
class FPVGrowthPresetViewportClient : public FEditorViewportClient
{
public:
	explicit FPVGrowthPresetViewportClient(const TSharedRef<FAdvancedPreviewScene>& InPreviewScene);
};
