// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorViewportClient.h"

class FAdvancedPreviewScene;

/** Minimal viewport client for the Growth Preset Browser's selected-preset preview - no gizmo, orbit camera only. */
class FPVGrowthPresetViewportClient : public FEditorViewportClient
{
public:
	explicit FPVGrowthPresetViewportClient(const TSharedRef<FAdvancedPreviewScene>& InPreviewScene);
};
