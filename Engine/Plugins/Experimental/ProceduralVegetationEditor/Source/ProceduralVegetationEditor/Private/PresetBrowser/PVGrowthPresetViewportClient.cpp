// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PresetBrowser/PVGrowthPresetViewportClient.h"

#include "AdvancedPreviewScene.h"
#include "UnrealWidget.h"

FPVGrowthPresetViewportClient::FPVGrowthPresetViewportClient(const TSharedRef<FAdvancedPreviewScene>& InPreviewScene)
	: FEditorViewportClient(nullptr, &InPreviewScene.Get())
{
	Widget->SetDefaultVisibility(false);

	ViewportType = LVT_Perspective;
	bSetListenerPosition = false;
	SetRealtime(true);

	SetViewLocation(FVector(-500.0f, -500.0f, 300.0f));
	SetViewRotation(FRotator(-20.0f, 45.0f, 0.0f));
}
