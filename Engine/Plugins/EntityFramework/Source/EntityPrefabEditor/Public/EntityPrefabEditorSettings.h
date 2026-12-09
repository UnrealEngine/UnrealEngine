// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorViewportCameraSpeedSettings.h"
#include "EntityPrefabEditorSettings.generated.h"

/**
 * Settings for the EntityPrefab asset editor
 */
UCLASS(config=EditorPerProjectUserSettings)
class UEntityPrefabEditorSettings : public UObject
{
	GENERATED_BODY()

public:
	UEntityPrefabEditorSettings();

	/** Indicates whether or not the grid must be shown by default when the editor is opened */
	UPROPERTY(config, EditAnywhere, Category="Grid")
	bool bShowGridByDefault;

	UPROPERTY(config, EditAnywhere, Category = "Lumen", meta = (DisplayName = "Enable Lumen GI by Default", ToolTip = "Enables Lumen Global Illumination by default in new entity prefab editor viewports. It can be toggled per viewport in the Show menu (Lighting Features). Lumen improves visuals and helps with setting up lighting in prefabs at the cost of memory and performance."))
	bool bEnableLumenGIByDefault;

	UPROPERTY(config, EditAnywhere, Category = "Lumen", meta = (DisplayName = "Enable Lumen Reflections by Default", ToolTip = "Enables Lumen Reflections by default in new entity prefab editor viewports. It can be toggled per viewport in the Show menu (Lighting Features). Lumen improves visuals and helps with setting up lighting in prefabs at the cost of memory and performance."))
	bool bEnableLumenReflectionsByDefault;

	UPROPERTY(config, EditAnywhere, Category = "Outliner")
	bool bShowParentRowsWhenFiltered;

	UPROPERTY(config, EditAnywhere, Category = "Outliner")
	bool bExpandNewRows;

	UPROPERTY(config, EditAnywhere, Category = "Outliner", meta = (ToolTip = "Show components in the outliner."))
	bool bShowComponentsInOutliner;

	UPROPERTY(config, EditAnywhere, Category = "Outliner", meta = (ToolTip = "Show entities in the outliner that have been removed from prefab instances."))
	bool bShowRemovedEntitiesInOutliner;

	UPROPERTY(config, EditAnywhere, Category = "Outliner", meta = (ToolTip = "Show components in the outliner that have been removed from prefab instances."))
	bool bShowRemovedComponentsInOutliner;

	/** The camera speed settings for the prefab editor viewport. */
	UPROPERTY(config, EditAnywhere, Category=Controls)
	FEditorViewportCameraSpeedSettings CameraSpeedSettings;
};
