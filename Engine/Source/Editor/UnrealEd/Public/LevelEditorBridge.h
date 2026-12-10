// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"
#include "UnrealWidgetFwd.h"

class FLevelEditorViewportClient;
class FProperty;
class FTypedElementViewportInteractionCustomization;
class IToolkitHost;

/**
 * Bridge to the level-editor functionality that UnrealEd needs by symbol rather than through the
 * name-loaded FLevelEditorModule vtable. Implemented and registered by the LevelEditor module.
 */
class ILevelEditorBridge
{
public:
	virtual ~ILevelEditorBridge() = default;

	virtual bool IsLocationGridSnapChecked() = 0;
	virtual void ToggleLocationGridSnap() = 0;
	virtual bool IsRotationGridSnapChecked() = 0;
	virtual void ToggleRotationGridSnap() = 0;
	virtual bool IsScaleGridSnapChecked() = 0;
	virtual void ToggleScaleGridSnap() = 0;

	virtual void OpenLevel() = 0;
	virtual bool CanOpenLevel() = 0;

	virtual FProperty* GetComponentEditTransformProperty(UE::Widget::EWidgetMode WidgetMode) = 0;

	virtual TUniquePtr<FTypedElementViewportInteractionCustomization> CreateActorElementViewportInteractionCustomization(FLevelEditorViewportClient* ViewportClient, IToolkitHost* ToolkitHost) = 0;
	virtual TUniquePtr<FTypedElementViewportInteractionCustomization> CreateComponentElementViewportInteractionCustomization(FLevelEditorViewportClient* ViewportClient, IToolkitHost* ToolkitHost) = 0;
};

UNREALED_API void SetLevelEditorBridge(ILevelEditorBridge* InBridge);

/** Returns the registered bridge, loading the LevelEditor module first if needed. */
UNREALED_API ILevelEditorBridge* GetLevelEditorBridge();
